using System;
using System.Runtime.InteropServices;
using System.Text;

namespace Velvet.Desktop;

internal enum ConnectionState
{
    Idle = 0,
    Connecting = 1,
    Streaming = 2,
    Reconnecting = 3,
}

/// <summary>Where the picture comes from.</summary>
internal enum SourceKind
{
    IPhone = 0,
    Webcam = 1,
}

internal enum CameraState
{
    Unavailable = 0,
    Ready = 1,
    InUse = 2,
}

[StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode, Pack = 8)]
internal struct EngineStatus
{
    public ConnectionState State;
    public CameraState Camera;
    public int Width;
    public int Height;
    public int Fps;
    public int BitrateKbps;
    public int HardwareDecode;
    public SourceKind Source;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceName;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)] public string Address;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string Decoder;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)] public string Message;
    /// <summary>Faces currently in the picture; -1 if the iPhone app, or this PC for a webcam, can't look for them.</summary>
    public int Faces;
    public int EffectsAvailable;
    public FramingState Framing;
    public int Reserved2;
}

/// <summary>Picture settings applied by the iPhone's camera (VELVET_PICTURE).</summary>
[StructLayout(LayoutKind.Sequential)]
internal struct EnginePicture
{
    public int Quality;
    public int Brightness;
    public int LockBrightness;
    /// <summary>0..100, negative = automatic.</summary>
    public int Warmth;
    public int LockFocus;
    public int Lens;
}

internal enum MicrophoneState
{
    Off = 0,
    /// <summary>VB-CABLE isn't installed, or is switched off in Windows.</summary>
    NoCable = 1,
    /// <summary>No sound from the iPhone: not connected, or its app is too old.</summary>
    Waiting = 2,
    NotAllowed = 3,
    On = 4,
}

[StructLayout(LayoutKind.Sequential)]
internal struct EngineMicrophone
{
    public MicrophoneState State;
    /// <summary>Loudest sound since the last call, 0..1.</summary>
    public float Level;
}

internal enum FramingState
{
    Off = 0,
    Follow = 1,
    Hold = 2,
    Pending = 3,
}

[StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode, Pack = 8)]
internal struct EngineDevice
{
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string Name;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)] public string Address;
    public ushort Port;
}

[StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode, Pack = 8)]
internal struct EngineWebcam
{
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string Name;
    /// <summary>Windows' ID of the device and the port it's in.</summary>
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 512)] public string Id;
}

/// <summary>P/Invoke bindings for VelvetEngine.dll (see windows/engine/VelvetEngine.h).</summary>
internal static class Engine
{
    private const string Dll = "VelvetEngine.dll";

    public const int PreviewWidth = 960;
    public const int PreviewHeight = 540;
    public const ushort DefaultPort = 5005;

    [DllImport(Dll, EntryPoint = "VELVET_Initialize")]
    public static extern int Initialize();

    [DllImport(Dll, EntryPoint = "VELVET_StartVirtualCamera")]
    public static extern int StartVirtualCamera();

    [DllImport(Dll, EntryPoint = "VELVET_Shutdown")]
    public static extern void Shutdown();

    [DllImport(Dll, EntryPoint = "VELVET_Connect", CharSet = CharSet.Unicode)]
    public static extern void Connect(string name, string address, ushort port);

    [DllImport(Dll, EntryPoint = "VELVET_ConnectWebcam", CharSet = CharSet.Unicode)]
    public static extern void ConnectWebcam(string name, string id, bool hasTwin);

    [DllImport(Dll, EntryPoint = "VELVET_GetConnectedWebcam")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetConnectedWebcam(out EngineWebcam webcam);

    /// <summary>The webcam that is really open, or null.</summary>
    public static EngineWebcam? GetConnectedWebcam() => GetConnectedWebcam(out EngineWebcam webcam) ? webcam : null;

    [DllImport(Dll, EntryPoint = "VELVET_GetWebcams")]
    private static extern int GetWebcams([Out] EngineWebcam[] webcams, int capacity);

    /// <summary>The webcams Windows knows. None is opened for this.</summary>
    public static EngineWebcam[] GetWebcams()
    {
        var buffer = new EngineWebcam[16];
        int count = GetWebcams(buffer, buffer.Length);
        Array.Resize(ref buffer, Math.Clamp(count, 0, buffer.Length));
        return buffer;
    }

    [DllImport(Dll, EntryPoint = "VELVET_Disconnect")]
    public static extern void Disconnect();

    [DllImport(Dll, EntryPoint = "VELVET_SetAutoReconnect")]
    public static extern void SetAutoReconnect([MarshalAs(UnmanagedType.Bool)] bool enabled);

    [DllImport(Dll, EntryPoint = "VELVET_SetHardwareDecode")]
    public static extern void SetHardwareDecode([MarshalAs(UnmanagedType.Bool)] bool enabled);

    [DllImport(Dll, EntryPoint = "VELVET_SetTransform")]
    public static extern void SetTransform([MarshalAs(UnmanagedType.Bool)] bool mirror, [MarshalAs(UnmanagedType.Bool)] bool rotate180);

    [DllImport(Dll, EntryPoint = "VELVET_SetPreviewEnabled")]
    public static extern void SetPreviewEnabled([MarshalAs(UnmanagedType.Bool)] bool enabled);

    [DllImport(Dll, EntryPoint = "VELVET_SetAutoFraming")]
    public static extern void SetAutoFraming([MarshalAs(UnmanagedType.Bool)] bool enabled, float tightness);

    [DllImport(Dll, EntryPoint = "VELVET_FrameOnce")]
    public static extern void FrameOnce();

    [DllImport(Dll, EntryPoint = "VELVET_ResetFraming")]
    public static extern void ResetFraming();

    [DllImport(Dll, EntryPoint = "VELVET_SetFormats")]
    public static extern int SetFormats(int captureWidth, int captureHeight, int width, int height, int fps);

    [DllImport(Dll, EntryPoint = "VELVET_SetRetouch")]
    public static extern void SetRetouch(float redness, float smoothing);

    [DllImport(Dll, EntryPoint = "VELVET_SetPicture")]
    public static extern void SetPicture(in EnginePicture picture);

    /// <summary>0 (near)..100 (far), negative = automatic.</summary>
    [DllImport(Dll, EntryPoint = "VELVET_SetFocus")]
    public static extern void SetFocus(int distance);

    /// <summary>Focuses once on a point of the shown picture, 0..1 from the top left.</summary>
    [DllImport(Dll, EntryPoint = "VELVET_FocusAt")]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static extern bool FocusAt(float x, float y);

    [DllImport(Dll, EntryPoint = "VELVET_SetBackgroundBlur")]
    public static extern void SetBackgroundBlur(int strength);

    [DllImport(Dll, EntryPoint = "VELVET_GetBackgroundName")]
    private static extern IntPtr GetBackgroundNamePointer(int id);

    /// <summary>Name of a built-in background scene (numbered from 1), or null past the last one.</summary>
    public static string? GetBackgroundName(int id) => Marshal.PtrToStringUni(GetBackgroundNamePointer(id));

    /// <summary>Shows a built-in scene instead of the room, 0 = the room.</summary>
    [DllImport(Dll, EntryPoint = "VELVET_SetBackground")]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static extern bool SetBackground(int id);

    [DllImport(Dll, EntryPoint = "VELVET_SetBackgroundFile", CharSet = CharSet.Unicode)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool SetBackgroundFile(string path, StringBuilder error, int errorCapacity);

    [DllImport(Dll, EntryPoint = "VELVET_CheckBackgroundFile", CharSet = CharSet.Unicode)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool CheckBackgroundFile(string path, StringBuilder error, int errorCapacity);

    /// <summary>Shows a picture instead of the room. Returns null, or what's wrong with the file.</summary>
    public static string? SetBackgroundFile(string path)
    {
        var error = new StringBuilder(256);
        return SetBackgroundFile(path, error, error.Capacity) ? null : error.ToString();
    }

    /// <summary>Checks a picture without using it. Returns null, or what's wrong with the file.</summary>
    public static string? CheckBackgroundFile(string path)
    {
        var error = new StringBuilder(256);
        return CheckBackgroundFile(path, error, error.Capacity) ? null : error.ToString();
    }

    /// <summary>Studio light on the people: direction 0 = off, 1 = left, 2 = front, 3 = right; strength 0..1; warmth -1..1.</summary>
    [DllImport(Dll, EntryPoint = "VELVET_SetLight")]
    public static extern void SetLight(int direction, float strength, float warmth);

    /// <summary>A background or the studio light is on, but the iPhone app is too old to say where the people are.
    /// For a webcam: this PC's person finder can't be started.</summary>
    [DllImport(Dll, EntryPoint = "VELVET_IsOutlineMissing")]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static extern bool IsOutlineMissing();

    /// <summary>The background or blur makes a webcam's picture jerky on this PC.</summary>
    [DllImport(Dll, EntryPoint = "VELVET_IsEffectTooSlow")]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static extern bool IsEffectTooSlow();

    [DllImport(Dll, EntryPoint = "VELVET_GetFilterName")]
    private static extern IntPtr GetFilterNamePointer(int id);

    /// <summary>Name of a built-in filter (numbered from 1), or null past the last one.</summary>
    public static string? GetFilterName(int id) => Marshal.PtrToStringUni(GetFilterNamePointer(id));

    [DllImport(Dll, EntryPoint = "VELVET_SetFilter")]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static extern bool SetFilter(int id);

    [DllImport(Dll, EntryPoint = "VELVET_SetFilterFile", CharSet = CharSet.Unicode)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool SetFilterFile(string path, StringBuilder error, int errorCapacity);

    [DllImport(Dll, EntryPoint = "VELVET_CheckFilterFile", CharSet = CharSet.Unicode)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool CheckFilterFile(string path, StringBuilder error, int errorCapacity);

    /// <summary>Uses a .cube file. Returns null, or what's wrong with the file.</summary>
    public static string? SetFilterFile(string path)
    {
        var error = new StringBuilder(256);
        return SetFilterFile(path, error, error.Capacity) ? null : error.ToString();
    }

    /// <summary>Checks a .cube file without using it. Returns null, or what's wrong with the file.</summary>
    public static string? CheckFilterFile(string path)
    {
        var error = new StringBuilder(256);
        return CheckFilterFile(path, error, error.Capacity) ? null : error.ToString();
    }

    /// <summary>Plays the iPhone's microphone into VB-CABLE, and into nothing else.</summary>
    [DllImport(Dll, EntryPoint = "VELVET_SetMicrophone")]
    public static extern void SetMicrophone([MarshalAs(UnmanagedType.Bool)] bool enabled, [MarshalAs(UnmanagedType.Bool)] bool muted);

    [DllImport(Dll, EntryPoint = "VELVET_GetMicrophone")]
    private static extern void GetMicrophone(out EngineMicrophone microphone);

    public static EngineMicrophone GetMicrophone()
    {
        GetMicrophone(out EngineMicrophone microphone);
        return microphone;
    }

    [DllImport(Dll, EntryPoint = "VELVET_SetBadge")]
    public static extern void SetBadge([MarshalAs(UnmanagedType.Bool)] bool show);

    [DllImport(Dll, EntryPoint = "VELVET_SetOverlay")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool SetOverlay(byte[]? bgra, int width, int height, int stride);

    /// <summary>Lays a see-through picture (premultiplied BGRA) over the finished one; null = nothing. The engine copies it. Any thread.</summary>
    public static bool SetOverlay(byte[]? bgra, int width, int height) => SetOverlay(bgra, width, height, width * 4);

    [DllImport(Dll, EntryPoint = "VELVET_SetAnimatedFrame")]
    private static extern void SetAnimatedFrame(int style, float strength, float speed, float size, uint rgb, [MarshalAs(UnmanagedType.Bool)] bool nameBar);

    /// <summary>Puts a moving frame around the picture, under the overlay; null = none.</summary>
    public static void SetAnimatedFrame(OverlayItem? item)
    {
        if (item == null) SetAnimatedFrame(0, 1, 1, 1, 0, false);
        else SetAnimatedFrame((int)item.Style, item.Glow / 100f, item.Speed / 100f, item.Border / 100f,
            Convert.ToUInt32(item.Accent.TrimStart('#'), 16), !string.IsNullOrWhiteSpace(item.Text));
    }

    [DllImport(Dll, EntryPoint = "VELVET_SetColor")]
    public static extern void SetColor(float strength, float contrast, float saturation, float vignette);

    [DllImport(Dll, EntryPoint = "VELVET_GetDevices")]
    private static extern int GetDevices([Out] EngineDevice[] devices, int capacity);

    [DllImport(Dll, EntryPoint = "VELVET_RefreshDevices")]
    public static extern void RefreshDevices();

    [DllImport(Dll, EntryPoint = "VELVET_GetStatus")]
    private static extern void GetStatus(out EngineStatus status);

    [DllImport(Dll, EntryPoint = "VELVET_GetPreviewFrame")]
    public static extern long GetPreviewFrame(IntPtr bgra, int stride, long lastFrameId);

    public static EngineStatus GetStatus()
    {
        GetStatus(out EngineStatus status);
        return status;
    }

    public static EngineDevice[] GetDevices()
    {
        var buffer = new EngineDevice[32];
        int count = GetDevices(buffer, buffer.Length);
        return buffer[..Math.Min(count, buffer.Length)];
    }

    public static string DescribeError(int hresult) =>
        $"0x{hresult:X8}: {Marshal.GetExceptionForHR(hresult)?.Message ?? "unknown error"}";
}
