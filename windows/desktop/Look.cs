namespace Velvet.Desktop;

/// <summary>A named set of picture, framing, background, light and retouch settings.
/// The defaults match <see cref="Settings"/>, so looks saved before an option existed still load.</summary>
internal sealed class Look
{
    public string Name { get; set; } = "";
    public int PictureQuality { get; set; }
    public int Brightness { get; set; } = 50;
    public bool LockBrightness { get; set; }
    public bool AutoWarmth { get; set; } = true;
    public int Warmth { get; set; } = 50;
    public bool LockFocus { get; set; }
    public bool ManualFocus { get; set; }
    public int FocusDistance { get; set; } = 80;
    public int Lens { get; set; }
    public bool BlurBackground { get; set; }
    public int BlurStrength { get; set; } = 50;
    public string Background { get; set; } = "";
    public int Light { get; set; }
    public int LightStrength { get; set; } = 60;
    public int LightWarmth { get; set; } = 50;
    public string Filter { get; set; } = "";
    public int FilterStrength { get; set; } = 100;
    public int Contrast { get; set; }
    public int Saturation { get; set; }
    public int Vignette { get; set; }
    public bool AutoFraming { get; set; }
    public int Framing { get; set; } = 50;
    public bool Retouch { get; set; }
    public int RednessReduction { get; set; } = 50;
    public int SkinSmoothing { get; set; } = 30;

    /// <summary>What screen readers announce in the list.</summary>
    public override string ToString() => Name;

    public static Look From(string name, Settings s) => new()
    {
        Name = name,
        PictureQuality = s.PictureQuality,
        Brightness = s.Brightness,
        LockBrightness = s.LockBrightness,
        AutoWarmth = s.AutoWarmth,
        Warmth = s.Warmth,
        LockFocus = s.LockFocus,
        ManualFocus = s.ManualFocus,
        FocusDistance = s.FocusDistance,
        Lens = s.Lens,
        BlurBackground = s.BlurBackground,
        BlurStrength = s.BlurStrength,
        Background = s.Background,
        Light = s.Light,
        LightStrength = s.LightStrength,
        LightWarmth = s.LightWarmth,
        Filter = s.Filter,
        FilterStrength = s.FilterStrength,
        Contrast = s.Contrast,
        Saturation = s.Saturation,
        Vignette = s.Vignette,
        AutoFraming = s.AutoFraming,
        Framing = s.Framing,
        Retouch = s.IsRetouchOn,
        RednessReduction = s.RednessReduction,
        SkinSmoothing = s.SkinSmoothing,
    };

    public void CopyTo(Settings s)
    {
        s.PictureQuality = PictureQuality;
        s.Brightness = Brightness;
        s.LockBrightness = LockBrightness;
        s.AutoWarmth = AutoWarmth;
        s.Warmth = Warmth;
        s.LockFocus = LockFocus;
        s.ManualFocus = ManualFocus;
        s.FocusDistance = FocusDistance;
        s.Lens = Lens;
        s.BlurBackground = BlurBackground;
        s.BlurStrength = BlurStrength;
        s.Background = Background ?? "";
        s.Light = Light;
        s.LightStrength = LightStrength;
        s.LightWarmth = LightWarmth;
        s.Filter = Filter ?? "";
        s.FilterStrength = FilterStrength;
        s.Contrast = Contrast;
        s.Saturation = Saturation;
        s.Vignette = Vignette;
        s.AutoFraming = AutoFraming;
        s.Framing = Framing;
        s.RetouchEnabled = Retouch;
        s.RednessReduction = RednessReduction;
        s.SkinSmoothing = SkinSmoothing;
    }
}
