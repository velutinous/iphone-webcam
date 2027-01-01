using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Windows.Threading;

namespace Velvet.Desktop;

internal sealed record DeviceItem(string Name, string Address, ushort Port, string WebcamId = "")
{
    /// <summary>The iPhone on the USB cable. Always in the list; the engine knows it by this address.</summary>
    public static readonly DeviceItem Cable = new("iPhone on the cable", "usb", Engine.DefaultPort);

    /// <summary>What screen readers announce in the list.</summary>
    public override string ToString() => Name;

    public bool IsWebcam => WebcamId.Length > 0;

    public string Endpoint => IsWebcam ? "Webcam" : Address == Cable.Address ? "USB, needs iTunes" : $"{Address}:{Port}";
}

/// <summary>
/// App-wide state and actions shared by the main window, the settings window and the tray menu:
/// polls the engine, keeps the device list, connects/disconnects and applies settings.
/// </summary>
internal sealed class AppController
{
    private readonly DispatcherTimer _pollTimer;
    private readonly DispatcherTimer _saveTimer;
    // Hands over the finished picture on its own thread.
    private readonly OverlayRenderer _overlays = new((bgra, width, height) => Engine.SetOverlay(bgra, width, height));
    private bool _userDisconnected;
    private bool _stopped;

    public AppController(Settings settings, string? cameraError, bool devMode)
    {
        Settings = settings;
        CameraError = cameraError;
        DevMode = devMode;

        _pollTimer = new DispatcherTimer(DispatcherPriority.Background) { Interval = TimeSpan.FromMilliseconds(300) };
        _pollTimer.Tick += (_, _) => Poll();

        // Sliders change values many times while dragging; write the settings file once they settle.
        _saveTimer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(600) };
        _saveTimer.Tick += (_, _) =>
        {
            _saveTimer.Stop();
            Settings.Save();
        };
    }

    public Settings Settings { get; }
    public string? CameraError { get; }
    public bool DevMode { get; }
    public EngineStatus Status { get; private set; }
    public IReadOnlyList<DeviceItem> Devices { get; private set; } = Array.Empty<DeviceItem>();

    /// <summary>Raised on the UI thread after every poll (~3 times per second).</summary>
    public event Action? Updated;

    public static string Version
    {
        get
        {
            string? version = typeof(AppController).Assembly
                .GetCustomAttributes(typeof(System.Reflection.AssemblyInformationalVersionAttribute), false)
                .OfType<System.Reflection.AssemblyInformationalVersionAttribute>()
                .FirstOrDefault()?.InformationalVersion;
            return version?.Split('+')[0] ?? "1.0.0";
        }
    }

    public void Start()
    {
        // Drawing takes a moment. If "Be right back" is still on from last time, the camera must not show until then.
        if (Settings.Overlays.FindLast(i => i.Kind == OverlayKind.Cover && i.Visible) is { } cover)
        {
            Engine.SetOverlay(OverlayRenderer.PlainPixel(cover), 1, 1);
        }
        ApplyAll();
        if (Settings.ConnectOnStartup && Settings.AutoReconnect && Settings.HasLastDevice) ConnectToLast();
        Poll();
        _pollTimer.Start();
    }

    /// <summary>Call before the engine shuts down, because the overlays are drawn on another thread. Can be called twice.</summary>
    public void Stop()
    {
        _pollTimer.Stop();
        if (!_stopped)
        {
            _stopped = true;
            _overlays.Dispose();
        }
        if (_saveTimer.IsEnabled)
        {
            _saveTimer.Stop();
            Settings.Save();
        }
    }

    // ----- Connection --------------------------------------------------------------------------

    public void Connect(DeviceItem device)
    {
        if (device.IsWebcam) ConnectWebcam(device.Name, device.WebcamId, HasTwin(Devices, device.WebcamId));
        else Connect(device.Name, device.Address, device.Port);
    }

    /// <summary>Connects to the camera that was used last. Check <see cref="Settings.HasLastDevice"/> first.</summary>
    public void ConnectToLast()
    {
        if (Settings.LastWebcamId.Length > 0) ConnectWebcam(Settings.LastDeviceName, Settings.LastWebcamId, Settings.LastWebcamHasTwin);
        else Connect(Settings.LastDeviceName, Settings.LastAddress, Settings.LastPort);
    }

    private static bool HasTwin(IEnumerable<DeviceItem> devices, string webcamId)
    {
        var webcams = devices.Where(d => d.IsWebcam).ToList();
        return webcams.Find(w => w.WebcamId == webcamId) is { } webcam && webcams.Exists(w => w.WebcamId != webcamId && w.Name == webcam.Name);
    }

    private void ConnectWebcam(string name, string id, bool hasTwin)
    {
        _userDisconnected = false;
        Settings.LastDeviceName = name;
        Settings.LastWebcamId = id;
        Settings.LastWebcamHasTwin = hasTwin;
        Settings.LastAddress = "";
        Settings.ConnectOnStartup = true;
        Settings.Save();
        Engine.ConnectWebcam(name, id, hasTwin);
        Poll();
    }

    public void Connect(string name, string address, ushort port)
    {
        _userDisconnected = false;
        Settings.LastDeviceName = name;
        Settings.LastAddress = address;
        Settings.LastPort = port;
        Settings.LastWebcamId = "";
        Settings.ConnectOnStartup = true;
        Settings.Save();
        StartAppleServiceIfNeeded(address);
        Engine.Connect(name, address, port);
        Poll();
    }

    /// <summary>The cable goes through a service that only runs while iTunes does, so open iTunes if it's closed.
    /// If that fails, the engine's message tells the user to open it.</summary>
    private static void StartAppleServiceIfNeeded(string address)
    {
        const int servicePort = 27015;
        if (address != DeviceItem.Cable.Address) return;
        string classic = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "iTunes", "iTunes.exe");
        try
        {
            if (IPGlobalProperties.GetIPGlobalProperties().GetActiveTcpListeners().Any(l => l.Port == servicePort)) return;
            string app = File.Exists(classic) ? classic : @"shell:AppsFolder\AppleInc.iTunes_nzyj5cx40ttqa!iTunes";
            Process.Start(new ProcessStartInfo(app) { UseShellExecute = true });
        }
        catch (Exception)
        {
            // iTunes isn't installed.
        }
    }

    /// <summary>Parses "192.168.1.23" or "192.168.1.23:5005" and connects; returns an error message or null.</summary>
    public string? ConnectByAddress(string text)
    {
        text = text.Trim();
        ushort port = Engine.DefaultPort;
        int colon = text.LastIndexOf(':');
        if (colon > 0)
        {
            if (!ushort.TryParse(text[(colon + 1)..], out port) || port == 0) return "Invalid port number.";
            text = text[..colon];
        }
        if (!IPAddress.TryParse(text, out IPAddress? ip) || ip.AddressFamily != AddressFamily.InterNetwork)
        {
            return "Enter an IPv4 address like 192.168.1.23 (shown in the iPhone app).";
        }
        Connect("", ip.ToString(), port);
        return null;
    }

    public void Disconnect()
    {
        _userDisconnected = true;
        Settings.ConnectOnStartup = false;
        Settings.Save();
        Engine.Disconnect();
        Poll();
    }

    public void RefreshDevices()
    {
        Engine.RefreshDevices();
        Devices = Array.Empty<DeviceItem>();
        Updated?.Invoke();
    }

    public bool IsConnectedTo(DeviceItem device) =>
        Status.State != ConnectionState.Idle && device.IsWebcam == (Status.Source == SourceKind.Webcam) &&
        (device.IsWebcam ? device.WebcamId == Settings.LastWebcamId // Poll keeps it up to date
         : string.IsNullOrEmpty(device.Name) ? Status.Address == device.Address : Status.DeviceName == device.Name);

    // ----- Settings ------------------------------------------------------------------------------

    public void ApplyAll()
    {
        Engine.SetAutoReconnect(Settings.AutoReconnect);
        Engine.SetHardwareDecode(Settings.HardwareDecode);
        ApplyFormat();
        ApplyPicture();
        ApplyBackground();
        ApplyLight();
        ApplyMicrophone();
        Engine.SetBadge(Settings.ShowBadge);
        ApplyColor();
        ApplyEffects();
        ApplyOverlays();
    }

    public VideoFormat Format => VideoFormat.FromId(Settings.OutputFormat);

    /// <summary>Raised when the camera format changes (from any window).</summary>
    public event Action? FormatChanged;

    public void SetFormat(VideoFormat format)
    {
        if (format.Id == Settings.OutputFormat) return;
        Settings.OutputFormat = format.Id;
        ApplyFormat();
        ApplyOverlays(); // drawn in the camera's size
        FormatChanged?.Invoke();
    }

    /// <summary>Also called before the virtual camera is registered, so it starts with the chosen format.</summary>
    public static void ApplyFormat(VideoFormat format) =>
        Engine.SetFormats(format.CaptureWidth, format.CaptureHeight, format.Width, format.Height, format.Fps);

    private void ApplyFormat() => ApplyFormat(Format);

    /// <summary>Sends the picture settings to the iPhone (now and on every connection) and schedules a save.</summary>
    public void ApplyPicture()
    {
        Engine.SetPicture(new EnginePicture
        {
            Quality = Settings.PictureQuality,
            Brightness = Settings.Brightness,
            LockBrightness = Settings.LockBrightness ? 1 : 0,
            Warmth = Settings.AutoWarmth ? -1 : Math.Clamp(Settings.Warmth, 0, 100),
            LockFocus = Settings.LockFocus ? 1 : 0,
            Lens = Settings.Lens,
        });
        Engine.SetFocus(Settings.ManualFocus ? Math.Clamp(Settings.FocusDistance, 0, 100) : -1);
        ScheduleSave();
    }

    public void ResetPicture()
    {
        Settings.ResetPicture();
        ApplyPicture();
    }

    private string _activeBackground = "";

    /// <summary>Shows the room, blurs it (on the iPhone, or here for a webcam) or puts a picture in its place, and schedules a save.
    /// The order matters: whatever hides the room next is there before the current one goes.</summary>
    public void ApplyBackground()
    {
        string background = Settings.Background;
        if (background.Length > 0 && background != _activeBackground) BackgroundItem.Use(background);
        Engine.SetBackgroundBlur(background.Length == 0 && Settings.BlurBackground ? Math.Clamp(Settings.BlurStrength, 1, 100) : 0);
        if (background.Length == 0) BackgroundItem.Use("");
        _activeBackground = background;
        ScheduleSave();
    }

    /// <summary>Pushes the studio light to the engine and schedules a save.</summary>
    public void ApplyLight()
    {
        Engine.SetLight(Math.Clamp(Settings.Light, 0, 3), Math.Clamp(Settings.LightStrength, 0, 100) / 100f,
            Math.Clamp(Settings.LightWarmth, 0, 100) / 50f - 1);
        ScheduleSave();
    }

    /// <summary>Saves the current settings as a look, replacing one with the same name.</summary>
    public Look SaveLook(string name)
    {
        var look = Look.From(name.Trim(), Settings);
        Settings.Looks.RemoveAll(l => string.Equals(l.Name, look.Name, StringComparison.CurrentCultureIgnoreCase));
        Settings.Looks.Add(look);
        Settings.Looks.Sort((a, b) => string.Compare(a.Name, b.Name, StringComparison.CurrentCultureIgnoreCase));
        ScheduleSave();
        return look;
    }

    public void DeleteLook(Look look)
    {
        Settings.Looks.Remove(look);
        ScheduleSave();
    }

    public void ApplyLook(Look look)
    {
        look.CopyTo(Settings);
        Engine.ResetFraming(); // a look doesn't include a "Frame me" crop
        ApplyPicture();
        ApplyBackground();
        ApplyLight();
        ApplyColor();
        ApplyEffects();
    }

    private string? _activeFilter;

    /// <summary>Pushes the filter and colour settings to the engine and schedules a save.</summary>
    public void ApplyColor()
    {
        if (Settings.Filter != _activeFilter) // reading a file takes a moment, so only when it changes
        {
            FilterItem.Use(Settings.Filter);
            _activeFilter = Settings.Filter;
        }
        Engine.SetColor(Settings.FilterStrength / 100f, Settings.Contrast / 100f, Settings.Saturation / 100f, Settings.Vignette / 100f);
        ScheduleSave();
    }

    /// <summary>On-demand framing: frame the face(s) now and keep that framing (turns auto-framing off).</summary>
    public void FrameOnce()
    {
        Settings.AutoFraming = false;
        Engine.SetAutoFraming(false, Settings.Framing / 100f);
        Engine.FrameOnce();
        ScheduleSave();
    }

    /// <summary>Back to the full picture (turns auto-framing off).</summary>
    public void ResetFraming()
    {
        Settings.AutoFraming = false;
        Engine.ResetFraming();
        ScheduleSave();
    }

    /// <summary>Pushes image/effect settings to the engine and schedules a save.</summary>
    public void ApplyEffects()
    {
        Engine.SetTransform(Settings.Mirror, Settings.Rotate180);
        Engine.SetAutoFraming(Settings.AutoFraming, Settings.Framing / 100f);
        bool retouch = Settings.IsRetouchOn;
        Engine.SetRetouch(retouch ? Settings.RednessReduction / 100f : 0, retouch ? Settings.SkinSmoothing / 100f : 0);
        ScheduleSave();
    }

    /// <summary>Draws the overlays again and schedules a save.</summary>
    public void ApplyOverlays()
    {
        if (_stopped) return;
        _overlays.Update(Settings.Overlays, Format.Width, Format.Height);
        // Under a cover nobody sees it, so the graphics card doesn't have to draw it.
        bool covered = Settings.Overlays.Exists(i => i.Kind == OverlayKind.Cover && i.Visible);
        Engine.SetAnimatedFrame(covered ? null : Settings.Overlays.Find(i => i.Kind == OverlayKind.Animated && i.Visible));
        ScheduleSave();
    }

    public void ApplyMicrophone()
    {
        Engine.SetMicrophone(Settings.UseMicrophone, Settings.MuteMicrophone);
        ScheduleSave();
    }

    public void SetBadge(bool show)
    {
        Settings.ShowBadge = show;
        Engine.SetBadge(show);
        ScheduleSave();
    }

    public void SetAutoReconnect(bool enabled)
    {
        Settings.AutoReconnect = enabled;
        Engine.SetAutoReconnect(enabled);
        ScheduleSave();
    }

    public void SetHardwareDecode(bool enabled)
    {
        Settings.HardwareDecode = enabled;
        Engine.SetHardwareDecode(enabled);
        ScheduleSave();
    }

    public void ScheduleSave()
    {
        _saveTimer.Stop();
        _saveTimer.Start();
    }

    // ----- Polling -------------------------------------------------------------------------------

    private void Poll()
    {
        Status = Engine.GetStatus();
        var devices = Engine.GetDevices()
            .Select(d => new DeviceItem(d.Name, d.Address, d.Port))
            .OrderBy(d => d.Name, StringComparer.CurrentCultureIgnoreCase)
            .ToList();
        // A webcam in another port has another ID.
        if (Status.Source == SourceKind.Webcam && Engine.GetConnectedWebcam() is { } open && open.Id != Settings.LastWebcamId)
        {
            Settings.LastWebcamId = open.Id;
            Settings.LastDeviceName = open.Name;
            ScheduleSave();
        }
        var webcams = Engine.GetWebcams()
            .Select(w => new DeviceItem(w.Name, "", 0, w.Id))
            .OrderBy(w => w.Name, StringComparer.CurrentCultureIgnoreCase).ThenBy(w => w.WebcamId, StringComparer.Ordinal);
        var all = devices.Append(DeviceItem.Cable).Concat(webcams).ToList();
        if (!all.SequenceEqual(Devices)) Devices = all;
        if (!Settings.LastWebcamHasTwin && HasTwin(all, Settings.LastWebcamId))
        {
            Settings.LastWebcamHasTwin = true;
            ScheduleSave();
        }

        // First run convenience: connect to the first phone that shows up. Never to a webcam: its light would
        // come on without anyone having asked for it.
        if (Status.State == ConnectionState.Idle && !_userDisconnected &&
            !Settings.HasLastDevice && devices.Count > 0)
        {
            Connect(devices[0]);
            return;
        }
        Updated?.Invoke();
    }
}
