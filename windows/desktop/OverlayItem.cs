using System;
using System.Text.Json.Serialization;

namespace Velvet.Desktop;

[JsonConverter(typeof(JsonStringEnumConverter<OverlayKind>))]
internal enum OverlayKind
{
    /// <summary>An own picture (<see cref="OverlayItem.File"/>), such as a logo or a photo.</summary>
    Picture,
    /// <summary>Free text.</summary>
    Text,
    /// <summary>A bar with a name (<see cref="OverlayItem.Text"/>) and a smaller line (<see cref="OverlayItem.Detail"/>).</summary>
    NameTag,
    /// <summary>The time of day.</summary>
    Clock,
    /// <summary>Counts down <see cref="OverlayItem.Minutes"/>.</summary>
    Timer,
    /// <summary>A border around the whole picture.</summary>
    Frame,
    /// <summary>Covers the whole picture, e.g. "Be right back".</summary>
    Cover,
    /// <summary>A moving frame around the whole picture, with room for a name (<see cref="OverlayItem.Text"/>). The engine draws it,
    /// under all other items, and there is only one.</summary>
    Animated,
}

/// <summary>The looks of an animated frame. The numbers are the engine's.</summary>
[JsonConverter(typeof(JsonStringEnumConverter<AnimatedStyle>))]
internal enum AnimatedStyle
{
    Hellfire = 1, Magma, NeonTube, NeonWaves, Storm, BlackSmoke, Cyber, Galaxy, RedOps, Toxic,
}

/// <summary>Something shown on top of the camera picture, in every app. Later items are in front.</summary>
internal sealed class OverlayItem
{
    public string Id { get; set; } = Guid.NewGuid().ToString("N");
    public OverlayKind Kind { get; set; }
    public bool Visible { get; set; } = true;

    /// <summary>Centre of the item as a fraction of the finished picture, 0..1 from the top left.
    /// Frame and Cover always fill the picture and ignore position, size and rotation.</summary>
    public double X { get; set; } = 0.5;
    public double Y { get; set; } = 0.5;
    /// <summary>2..100 % of the picture's height: the height of a picture, or of one line of the main text.</summary>
    public double Size { get; set; } = 20;
    /// <summary>-180..180 degrees, clockwise.</summary>
    public double Rotation { get; set; }
    /// <summary>5..100 %.</summary>
    public int Opacity { get; set; } = 100;

    public string Text { get; set; } = "";
    /// <summary>Second, smaller line of a name tag or cover.</summary>
    public string Detail { get; set; } = "";
    /// <summary>File name (no folder) of a picture in <see cref="Settings.OverlaysFolder"/>.</summary>
    public string File { get; set; } = "";
    /// <summary>Text colour, "#RRGGBB".</summary>
    public string Color { get; set; } = "#FFFFFF";
    /// <summary>Colour of the bar, frame, cover or box behind text, "#RRGGBB".</summary>
    public string Accent { get; set; } = "#7B2340";
    /// <summary>A rounded box in the accent colour behind Text, Clock and Timer.</summary>
    public bool Box { get; set; }
    /// <summary>1..60, for a timer.</summary>
    public int Minutes { get; set; } = 5;
    /// <summary>When a running timer reaches zero; null while it waits to be started.</summary>
    public DateTime? EndsAtUtc { get; set; }

    // Only for an animated frame; its colour is Accent.
    public AnimatedStyle Style { get; set; } = AnimatedStyle.Hellfire;
    /// <summary>20..150 %: how bright it glows.</summary>
    public int Glow { get; set; } = 100;
    /// <summary>10..300 %.</summary>
    public int Speed { get; set; } = 100;
    /// <summary>50..150 %: how wide the border is.</summary>
    public int Border { get; set; } = 100;

    [JsonIgnore]
    public bool FillsPicture => Kind is OverlayKind.Frame or OverlayKind.Cover or OverlayKind.Animated;

    public OverlayItem Clone() => (OverlayItem)MemberwiseClone();
}
