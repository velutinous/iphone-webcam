using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace Velvet.Desktop;

/// <summary>User settings, stored in %APPDATA%\Velvet\settings.json.</summary>
internal sealed class Settings
{
    public string LastDeviceName { get; set; } = "";
    public string LastAddress { get; set; } = "";
    public ushort LastPort { get; set; } = Engine.DefaultPort;
    /// <summary>Windows' ID of the webcam that was used last; empty if it was an iPhone.</summary>
    public string LastWebcamId { get; set; } = "";
    /// <summary>Another webcam with the same name was there too, so only the ID tells them apart.</summary>
    public bool LastWebcamHasTwin { get; set; }
    /// <summary>Reconnect to the last camera on startup. Cleared when the user disconnects manually.</summary>
    public bool ConnectOnStartup { get; set; } = true;
    public bool AutoReconnect { get; set; } = true;
    public bool HardwareDecode { get; set; } = true;
    public bool Mirror { get; set; }
    public bool Rotate180 { get; set; }
    public bool AutoFraming { get; set; }
    /// <summary>0 = wide, 100 = tight.</summary>
    public int Framing { get; set; } = 50;
    /// <summary>Camera format id, see <see cref="VideoFormat.All"/> (e.g. "1080p30").</summary>
    public string OutputFormat { get; set; } = VideoFormat.Default.Id;
    /// <summary>0 = standard, 1 = high, 2 = maximum.</summary>
    public int PictureQuality { get; set; }
    /// <summary>0..100, 50 = neutral.</summary>
    public int Brightness { get; set; } = 50;
    public bool LockBrightness { get; set; }
    public bool AutoWarmth { get; set; } = true;
    /// <summary>0 = cool, 100 = warm; used when automatic colour is off.</summary>
    public int Warmth { get; set; } = 50;
    public bool LockFocus { get; set; }
    /// <summary>Focus by hand with <see cref="FocusDistance"/>; wins over <see cref="LockFocus"/>.</summary>
    public bool ManualFocus { get; set; }
    /// <summary>0 = near, 100 = far.</summary>
    public int FocusDistance { get; set; } = 80;
    /// <summary>0 = main, 1 = ultra-wide, 2 = telephoto.</summary>
    public int Lens { get; set; }
    public bool BlurBackground { get; set; }
    /// <summary>1..100, used when the background blur is on.</summary>
    public int BlurStrength { get; set; } = 50;
    /// <summary>Shown instead of the room: "" (nothing), "builtin:3" or "file:Name.jpg" (see <see cref="BackgroundItem"/>).
    /// Wins over <see cref="BlurBackground"/>.</summary>
    public string Background { get; set; } = "";
    /// <summary>Studio light: 0 = off, 1 = from the left, 2 = from the front, 3 = from the right.</summary>
    public int Light { get; set; }
    /// <summary>1..100, used when the studio light is on.</summary>
    public int LightStrength { get; set; } = 60;
    /// <summary>0 = cool, 50 = neutral, 100 = warm.</summary>
    public int LightWarmth { get; set; } = 50;

    /// <summary>Colour filter: "" (none), "builtin:3" or "file:Name.cube" (see <see cref="FilterItem"/>).</summary>
    public string Filter { get; set; } = "";
    /// <summary>0..100, how much of the filter to use.</summary>
    public int FilterStrength { get; set; } = 100;
    /// <summary>-100..100, 0 = unchanged.</summary>
    public int Contrast { get; set; }
    /// <summary>-100..100, 0 = unchanged.</summary>
    public int Saturation { get; set; }
    /// <summary>0..100, darker corners.</summary>
    public int Vignette { get; set; }

    /// <summary>Play the iPhone's microphone into VB-CABLE, so apps can use it.</summary>
    public bool UseMicrophone { get; set; }
    public bool MuteMicrophone { get; set; }

    /// <summary>Show the Velvet badge on the picture, which helps other people find the app.</summary>
    public bool ShowBadge { get; set; } = true;
    /// <summary>The note that explains the badge was answered.</summary>
    public bool BadgeNoteSeen { get; set; }

    /// <summary>Saved looks, in alphabetical order.</summary>
    public List<Look> Looks { get; set; } = new();

    /// <summary>Shown on top of the picture, the last one in front. Not part of a look.</summary>
    [JsonConverter(typeof(OverlayListConverter))]
    public List<OverlayItem> Overlays { get; set; } = new();
    public const int MaxOverlays = 20;

    /// <summary>Retouch on/off; the strengths below are kept when it's switched off.
    /// Null in settings from version 1.1, where retouch was on whenever a strength was above 0.</summary>
    public bool? RetouchEnabled { get; set; }
    /// <summary>0..100 %.</summary>
    public int RednessReduction { get; set; } = 50;
    /// <summary>0..100 %.</summary>
    public int SkinSmoothing { get; set; } = 30;
    /// <summary>Closing the window hides it to the tray (true) or exits the app (false).</summary>
    public bool CloseToTray { get; set; } = true;
    /// <summary>"System", "Light" or "Dark".</summary>
    public string Theme { get; set; } = "System";
    public bool ShowStatusPanel { get; set; } = true;
    public bool TrayHintShown { get; set; }

    [JsonIgnore]
    public bool HasLastDevice => !string.IsNullOrEmpty(LastAddress) || !string.IsNullOrEmpty(LastWebcamId);

    [JsonIgnore]
    public bool IsRetouchOn => RetouchEnabled ?? (RednessReduction > 0 || SkinSmoothing > 0);

    public void ResetPicture()
    {
        var defaults = new Settings();
        PictureQuality = defaults.PictureQuality;
        Brightness = defaults.Brightness;
        LockBrightness = defaults.LockBrightness;
        AutoWarmth = defaults.AutoWarmth;
        Warmth = defaults.Warmth;
        LockFocus = defaults.LockFocus;
        ManualFocus = defaults.ManualFocus;
        FocusDistance = defaults.FocusDistance;
        Lens = defaults.Lens;
    }

    private static string FilePath = Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "Velvet", "settings.json");

    /// <summary>Settings of iPhone Webcam, the app Velvet is based on; taken over on the first start.</summary>
    private static readonly string OldFilePath = Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "IPhoneWebcam", "settings.json");

    /// <summary>Use a separate settings file (development instances, see App --dev).</summary>
    public static void UseProfile(string folderName) =>
        FilePath = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), folderName, "settings.json");

    /// <summary>Folder next to the settings that holds the imported .cube files.</summary>
    public static string FiltersFolder => Path.Combine(Path.GetDirectoryName(FilePath)!, "Filters");

    /// <summary>Folder next to the settings that holds the added background pictures.</summary>
    public static string BackgroundsFolder => Path.Combine(Path.GetDirectoryName(FilePath)!, "Backgrounds");

    /// <summary>Folder next to the settings that holds the pictures used as overlays.</summary>
    public static string OverlaysFolder => Path.Combine(Path.GetDirectoryName(FilePath)!, "Overlays");

    /// <summary>True if overlays may have been left out while loading. Their pictures are kept then, in case the file is put back.</summary>
    internal static bool OverlaysLost { get; set; }

    private static readonly JsonSerializerOptions JsonOptions = new() { WriteIndented = true };

    public static Settings Load()
    {
        try
        {
            if (File.Exists(FilePath))
            {
                return Read(FilePath);
            }
            if (File.Exists(OldFilePath))
            {
                Settings old = Read(OldFilePath);
                // The old cable tool listened on this address.
                if (old.LastAddress == "127.0.0.1")
                {
                    old.LastDeviceName = DeviceItem.Cable.Name;
                    old.LastAddress = DeviceItem.Cable.Address;
                }
                return old;
            }
        }
        catch (Exception)
        {
            // Corrupt or unreadable settings: start with defaults.
            OverlaysLost = true;
        }
        return new Settings { RetouchEnabled = false };
    }

    private static Settings Read(string path)
    {
        Settings settings = JsonSerializer.Deserialize<Settings>(File.ReadAllText(path)) ?? new Settings();
        settings.Looks ??= new();
        settings.Filter ??= "";
        settings.LastWebcamId ??= "";
        settings.Background ??= "";
        settings.Looks.RemoveAll(look => string.IsNullOrWhiteSpace(look?.Name));
        settings.Overlays = RepairOverlays(settings.Overlays, DateTime.UtcNow);
        return settings;
    }

    /// <summary>Makes a list from a damaged or hand-edited file safe to use.</summary>
    internal static List<OverlayItem> RepairOverlays(List<OverlayItem>? items, DateTime now)
    {
        var repaired = new List<OverlayItem>();
        var ids = new HashSet<string>();
        foreach (OverlayItem? item in items ?? new())
        {
            if (item == null || !Enum.IsDefined(item.Kind))
            {
                OverlaysLost = true;
                continue;
            }
            var defaults = new OverlayItem();
            if (string.IsNullOrWhiteSpace(item.Id) || !ids.Add(item.Id))
            {
                item.Id = defaults.Id;
                ids.Add(item.Id);
            }
            item.X = Number(item.X, 0, 1, defaults.X);
            item.Y = Number(item.Y, 0, 1, defaults.Y);
            item.Size = Number(item.Size, 2, 100, defaults.Size);
            item.Rotation = Number(item.Rotation, -180, 180, defaults.Rotation);
            // A cover is there to hide the picture, so it never lets it through.
            item.Opacity = item.Kind == OverlayKind.Cover ? 100 : Math.Clamp(item.Opacity, 5, 100);
            item.Text = Shorten(item.Text);
            item.Detail = Shorten(item.Detail);
            item.File ??= "";
            item.Color = ParseColor(item.Color) ?? defaults.Color;
            item.Accent = ParseColor(item.Accent) ?? defaults.Accent;
            item.Minutes = Math.Clamp(item.Minutes, 1, 60);
            if (!Enum.IsDefined(item.Style)) item.Style = defaults.Style;
            item.Glow = Math.Clamp(item.Glow, 20, 150);
            item.Speed = Math.Clamp(item.Speed, 10, 300);
            item.Border = Math.Clamp(item.Border, 50, 150);
            // A countdown that ended while Velvet was closed waits to be started again. One that would
            // run longer than it can (the PC's clock was changed) does too.
            if (item.EndsAtUtc is { } end && (end <= now || end > now.AddMinutes(item.Minutes))) item.EndsAtUtc = null;
            if (item.Kind == OverlayKind.Animated)
            {
                // Only one, behind everything else.
                if (repaired.Exists(i => i.Kind == OverlayKind.Animated)) OverlaysLost = true;
                else repaired.Insert(0, item);
                continue;
            }
            repaired.Add(item);
        }
        // Too many: covers stay, because someone may rely on being hidden.
        while (repaired.Count > MaxOverlays)
        {
            int last = repaired.FindLastIndex(i => i.Kind != OverlayKind.Cover);
            repaired.RemoveAt(last >= 0 ? last : repaired.Count - 1);
            OverlaysLost = true;
        }
        return repaired;

        static double Number(double value, double min, double max, double fallback) =>
            double.IsFinite(value) ? Math.Clamp(value, min, max) : fallback;
        static string Shorten(string? text) => text == null ? "" : text.Length > 500 ? text[..500] : text;
    }

    /// <summary>"#RRGGBB" from what someone typed ("7b2340", "#fff"), or null if it isn't a colour.</summary>
    internal static string? ParseColor(string? text)
    {
        string hex = (text ?? "").Trim().TrimStart('#').ToUpperInvariant();
        if (hex.Length == 3) hex = string.Concat(hex.Select(c => new string(c, 2)));
        return hex.Length == 6 && hex.All(char.IsAsciiHexDigit) ? "#" + hex : null;
    }

    public void Save()
    {
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(FilePath)!);
            File.WriteAllText(FilePath, JsonSerializer.Serialize(this, JsonOptions));
        }
        catch (Exception)
        {
            // Settings are a convenience; never crash because they can't be written.
        }
    }
}

/// <summary>Reads the overlays one by one, so a damaged one is left out instead of losing every setting.</summary>
internal sealed class OverlayListConverter : JsonConverter<List<OverlayItem>>
{
    public override List<OverlayItem> Read(ref Utf8JsonReader reader, Type type, JsonSerializerOptions options)
    {
        var items = new List<OverlayItem>();
        using JsonDocument document = JsonDocument.ParseValue(ref reader);
        if (document.RootElement.ValueKind != JsonValueKind.Array)
        {
            Settings.OverlaysLost = true;
            return items;
        }
        foreach (JsonElement element in document.RootElement.EnumerateArray())
        {
            try
            {
                if (element.Deserialize<OverlayItem>(options) is { } item) items.Add(item);
            }
            catch (Exception ex) when (ex is JsonException or InvalidOperationException or FormatException)
            {
                // Damaged, or from a newer version.
                Settings.OverlaysLost = true;
            }
        }
        return items;
    }

    public override void Write(Utf8JsonWriter writer, List<OverlayItem> value, JsonSerializerOptions options)
    {
        writer.WriteStartArray();
        foreach (OverlayItem item in value) JsonSerializer.Serialize(writer, item, options);
        writer.WriteEndArray();
    }
}
