using System;
using System.Collections.Generic;
using System.Linq;
using System.Windows;
using System.Windows.Automation.Peers;
using System.Windows.Input;
using System.Windows.Media;

namespace Velvet.Desktop;

/// <summary>
/// Lies on top of the preview to select, move and resize overlays with the mouse or the keyboard. It only draws
/// outlines and guide lines; the overlays themselves are already in the preview picture.
/// Clicks that have nothing to do with an overlay go through to the picture below.
/// </summary>
public sealed class OverlayCanvas : FrameworkElement
{
    private const double HandleSize = 9;
    private const double HandleReach = 10;
    private const double OutlineGap = 4;
    private const double SnapReach = 7;
    private const double DragStart = 3;

    private static readonly Pen Shadow = MakePen("#99000000", 3.5);
    private static readonly Pen Outline = MakePen("#FFFFFFFF", 1.5);
    private static readonly Pen FocusedOutline = MakePen("#FFFFFFFF", 2.5);
    private static readonly Pen HoverOutline = MakePen("#B3FFFFFF", 1);
    private static readonly Pen Guide = MakePen("#FFFF5CA8", 1);
    private static readonly Pen HandleEdge = MakePen("#99000000", 1);

    private enum Grip { None, Move, Resize }

    private AppController? _controller;
    private OverlayItem? _selected;
    private OverlayItem? _hovered;
    private bool _active;

    // While the mouse button is down on an item.
    private Grip _grip;
    private bool _moved;
    private Point _pressed;
    private (double X, double Y, double Size) _before;
    private double? _guideX, _guideY;

    public OverlayCanvas()
    {
        FocusVisualStyle = null; // the outline gets thicker instead
        Focusable = false;
        GotKeyboardFocus += (_, _) => InvalidateVisual();
        LostKeyboardFocus += (_, _) => InvalidateVisual();
    }

    /// <summary>An item was clicked, or null: the selection was given up.</summary>
    internal event Action<OverlayItem?>? SelectionRequested;
    /// <summary>The selected item was moved or resized.</summary>
    internal event Action? ItemChanged;
    internal event Action? DeleteRequested;

    internal void Attach(AppController controller) => _controller = controller;

    /// <summary>False while there is no picture to work on.</summary>
    internal bool Active
    {
        get => _active;
        set
        {
            if (_active == value) return;
            _active = value;
            if (!value) EndDrag();
            _hovered = null;
            Refresh();
        }
    }

    internal OverlayItem? Selected
    {
        get => _selected;
        set
        {
            if (_selected != value) EndDrag();
            _selected = value;
            Refresh();
        }
    }

    /// <summary>Call after an item changed.</summary>
    internal void Refresh()
    {
        Focusable = HasOutline;
        InvalidateVisual();
    }

    /// <summary>A mouse position as a fraction of the picture, or null outside of it.</summary>
    internal Point? PictureSpot(Point mouse)
    {
        Rect area = Area;
        if (!_active || area.IsEmpty || !area.Contains(mouse)) return null;
        return new Point((mouse.X - area.X) / area.Width, (mouse.Y - area.Y) / area.Height);
    }

    private double Aspect => _controller is { } c ? (double)c.Format.Width / c.Format.Height : 16.0 / 9;

    // Where PreviewImage (Stretch=Uniform) puts its bitmap, which has the same shape for every camera format.
    private Rect Area => OverlayGeometry.PictureArea(RenderSize, (double)Engine.PreviewWidth / Engine.PreviewHeight);

    private bool HasOutline => _active && _selected != null && IsSeen(_selected);

    /// <summary>In the picture, at a place of its own, and not behind a "Be right back".</summary>
    private bool IsSeen(OverlayItem item)
    {
        if (!item.Visible || item.FillsPicture || _controller == null) return false;
        List<OverlayItem> items = _controller.Settings.Overlays;
        return !items.Skip(items.IndexOf(item) + 1).Any(i => i.Kind == OverlayKind.Cover && i.Visible);
    }

    private OverlayShape ShapeOf(OverlayItem item) =>
        OverlayGeometry.Place(OverlayRenderer.Bounds(item, Aspect), new Point(item.X, item.Y), item.Rotation, Area);

    // ----- Mouse -------------------------------------------------------------------------------

    /// <summary>The front-most item under the mouse. Frames and covers lie over everything, so they are never hit.</summary>
    private OverlayItem? ItemAt(Point p)
    {
        // Parts that stick out of the picture can't be seen, so they can't be clicked either.
        if (!_active || _controller == null || !Area.Contains(p)) return null;
        return _controller.Settings.Overlays.LastOrDefault(i => IsSeen(i) && ShapeOf(i).Contains(p, 2));
    }

    private int HandleAt(Point p) => HasOutline ? ShapeOf(_selected!).HandleAt(p, OutlineGap, HandleReach) : -1;

    /// <summary>Takes the mouse only over an item, or while something is selected (a click next to it gives that up).</summary>
    protected override HitTestResult? HitTestCore(PointHitTestParameters hit) =>
        _active && (_grip != Grip.None || HasOutline || ItemAt(hit.HitPoint) != null) ? new PointHitTestResult(this, hit.HitPoint) : null;

    protected override void OnMouseLeftButtonDown(MouseButtonEventArgs e)
    {
        base.OnMouseLeftButtonDown(e);
        e.Handled = true; // the picture below would focus the camera
        Point p = e.GetPosition(this);
        Grip grip = HandleAt(p) >= 0 ? Grip.Resize : Grip.Move;
        if (grip == Grip.Move)
        {
            OverlayItem? item = ItemAt(p);
            if (item != _selected) SelectionRequested?.Invoke(item);
        }
        if (!HasOutline) return;
        Focus();
        _before = (_selected!.X, _selected.Y, _selected.Size);
        _pressed = p;
        _moved = false;
        if (CaptureMouse()) _grip = grip;
    }

    protected override void OnMouseMove(MouseEventArgs e)
    {
        base.OnMouseMove(e);
        Point p = e.GetPosition(this);
        if (_grip == Grip.None || _selected == null)
        {
            Hover(p);
            return;
        }
        // A click with a slightly unsteady hand shouldn't move anything.
        if (!_moved && (p - _pressed).Length < DragStart) return;
        _moved = true;
        if (_grip == Grip.Move) Move(p);
        else Resize(p);
        ItemChanged?.Invoke();
        InvalidateVisual();
    }

    private void Move(Point p)
    {
        OverlayItem item = _selected!;
        Rect area = Area;
        if (area.IsEmpty) return;
        item.X = Math.Clamp(_before.X + (p.X - _pressed.X) / area.Width, 0, 1);
        item.Y = Math.Clamp(_before.Y + (p.Y - _pressed.Y) / area.Height, 0, 1);
        _guideX = _guideY = null;
        if (Keyboard.Modifiers.HasFlag(ModifierKeys.Control)) return; // free placement

        Rect extent = ShapeOf(item).Extent;
        double margin = OverlayGeometry.Margin * area.Height;
        (double dx, _guideX) = OverlayGeometry.Snap(extent.Left, extent.Right, area.Left, area.Right, margin, SnapReach);
        (double dy, _guideY) = OverlayGeometry.Snap(extent.Top, extent.Bottom, area.Top, area.Bottom, margin, SnapReach);
        item.X = Math.Clamp(item.X + dx / area.Width, 0, 1);
        item.Y = Math.Clamp(item.Y + dy / area.Height, 0, 1);
    }

    private void Resize(Point p)
    {
        Point centre = ShapeOf(_selected!).Centre;
        _selected!.Size = OverlayGeometry.Resize(_before.Size, centre, _pressed, p);
    }

    protected override void OnMouseLeftButtonUp(MouseButtonEventArgs e)
    {
        base.OnMouseLeftButtonUp(e);
        if (_grip == Grip.None) return;
        e.Handled = true;
        EndDrag();
        Hover(e.GetPosition(this));
    }

    protected override void OnLostMouseCapture(MouseEventArgs e)
    {
        base.OnLostMouseCapture(e);
        EndDrag();
    }

    protected override void OnMouseLeave(MouseEventArgs e)
    {
        base.OnMouseLeave(e);
        if (_hovered == null) return;
        _hovered = null;
        InvalidateVisual();
    }

    private void EndDrag()
    {
        if (_grip == Grip.None) return;
        _grip = Grip.None; // first, because releasing the mouse comes back here
        _guideX = _guideY = null;
        ReleaseMouseCapture();
        InvalidateVisual();
    }

    private void Hover(Point p)
    {
        int handle = HandleAt(p);
        OverlayItem? item = handle >= 0 ? _selected : ItemAt(p);
        Cursor = handle >= 0 ? ResizeCursor(handle) : item != null ? Cursors.SizeAll : Cursors.Arrow;
        if (item == _hovered) return;
        _hovered = item;
        InvalidateVisual();
    }

    /// <summary>The arrow that points away from the centre, also for a turned item.</summary>
    private Cursor ResizeCursor(int handle)
    {
        OverlayShape shape = ShapeOf(_selected!);
        Vector v = shape.Corners(OutlineGap)[handle] - shape.Centre;
        double angle = (Math.Atan2(v.Y, v.X) * 180 / Math.PI + 360) % 180;
        return angle < 22.5 || angle >= 157.5 ? Cursors.SizeWE : angle < 67.5 ? Cursors.SizeNWSE : angle < 112.5 ? Cursors.SizeNS : Cursors.SizeNESW;
    }

    // ----- Keyboard ------------------------------------------------------------------------------

    protected override void OnKeyDown(KeyEventArgs e)
    {
        base.OnKeyDown(e);
        if (!HasOutline || e.Handled) return;
        double step = Keyboard.Modifiers.HasFlag(ModifierKeys.Shift) ? 0.025 : 0.0025;
        switch (e.Key)
        {
            case Key.Left: Nudge(-step, 0); break;
            case Key.Right: Nudge(step, 0); break;
            case Key.Up: Nudge(0, -step * Aspect); break;
            case Key.Down: Nudge(0, step * Aspect); break;
            case Key.Delete when _grip == Grip.None: DeleteRequested?.Invoke(); break;
            case Key.Escape when _grip != Grip.None: // take the drag back
                (_selected!.X, _selected.Y, _selected.Size) = _before;
                EndDrag();
                ItemChanged?.Invoke();
                break;
            case Key.Escape: SelectionRequested?.Invoke(null); break;
            default: return;
        }
        e.Handled = true;
    }

    private void Nudge(double dx, double dy)
    {
        if (_grip != Grip.None) return;
        _selected!.X = Math.Clamp(_selected.X + dx, 0, 1);
        _selected.Y = Math.Clamp(_selected.Y + dy, 0, 1);
        ItemChanged?.Invoke();
        InvalidateVisual();
    }

    /// <summary>A plain element is invisible to screen readers.</summary>
    protected override AutomationPeer OnCreateAutomationPeer() => new FrameworkElementAutomationPeer(this);

    // ----- Drawing ---------------------------------------------------------------------------------

    protected override void OnRender(DrawingContext context)
    {
        if (!_active || _controller == null) return;
        Rect area = Area;
        if (area.IsEmpty) return;

        if (_guideX is { } x) context.DrawLine(Guide, new Point(x, area.Top), new Point(x, area.Bottom));
        if (_guideY is { } y) context.DrawLine(Guide, new Point(area.Left, y), new Point(area.Right, y));

        if (_hovered is { } hovered && hovered != _selected && _controller.Settings.Overlays.Contains(hovered) && IsSeen(hovered))
        {
            DrawOutline(context, HoverOutline, ShapeOf(hovered).Corners(OutlineGap));
        }
        if (!HasOutline) return;

        Point[] corners = ShapeOf(_selected!).Corners(OutlineGap);
        DrawOutline(context, Shadow, corners);
        DrawOutline(context, IsKeyboardFocused ? FocusedOutline : Outline, corners);
        foreach (Point corner in corners)
        {
            context.DrawEllipse(Brushes.White, HandleEdge, corner, HandleSize / 2, HandleSize / 2);
        }
    }

    private static void DrawOutline(DrawingContext context, Pen pen, Point[] corners)
    {
        var geometry = new StreamGeometry();
        using (StreamGeometryContext path = geometry.Open())
        {
            path.BeginFigure(corners[0], false, true);
            path.PolyLineTo(corners.Skip(1).ToList(), true, true);
        }
        geometry.Freeze();
        context.DrawGeometry(null, pen, geometry);
    }

    private static Pen MakePen(string color, double thickness)
    {
        var pen = new Pen(new SolidColorBrush((Color)ColorConverter.ConvertFromString(color)), thickness) { LineJoin = PenLineJoin.Round };
        pen.Freeze();
        return pen;
    }
}

/// <summary>An item's box on the screen: turned by <see cref="Rotation"/> degrees around <see cref="Centre"/>.</summary>
internal readonly record struct OverlayShape(Rect Box, Point Centre, double Rotation)
{
    /// <summary>Top left, top right, bottom right, bottom left (before turning), with some space around the box.</summary>
    public Point[] Corners(double gap)
    {
        Rect box = Rect.Inflate(Box, gap, gap);
        Point centre = Centre;
        double rotation = Rotation;
        return new[] { box.TopLeft, box.TopRight, box.BottomRight, box.BottomLeft }
            .Select(p => OverlayGeometry.Rotate(p, centre, rotation)).ToArray();
    }

    /// <summary>The upright box around the turned one.</summary>
    public Rect Extent
    {
        get
        {
            Point[] c = Corners(0);
            return new Rect(new Point(c.Min(p => p.X), c.Min(p => p.Y)), new Point(c.Max(p => p.X), c.Max(p => p.Y)));
        }
    }

    public bool Contains(Point p, double gap) => Rect.Inflate(Box, gap, gap).Contains(OverlayGeometry.Rotate(p, Centre, -Rotation));

    /// <summary>Number of the corner within reach, nearest first, or -1.</summary>
    public int HandleAt(Point p, double gap, double reach)
    {
        Point[] corners = Corners(gap);
        int nearest = 0;
        for (int i = 1; i < corners.Length; i++)
        {
            if ((corners[i] - p).Length < (corners[nearest] - p).Length) nearest = i;
        }
        return (corners[nearest] - p).Length <= reach ? nearest : -1;
    }
}

/// <summary>The arithmetic behind the canvas, without any state.</summary>
internal static class OverlayGeometry
{
    /// <summary>Space that items like to keep from the picture's edge, as a fraction of its height.</summary>
    public const double Margin = 0.04;

    /// <summary>Where a picture with Stretch=Uniform ends up inside its host.</summary>
    public static Rect PictureArea(Size host, double aspect)
    {
        if (!(host.Width > 0 && host.Height > 0 && aspect > 0)) return Rect.Empty;
        double width = Math.Min(host.Width, host.Height * aspect), height = width / aspect;
        return new Rect((host.Width - width) / 2, (host.Height - height) / 2, width, height);
    }

    /// <summary>From fractions of the picture to the screen.</summary>
    public static OverlayShape Place(Rect bounds, Point centre, double rotation, Rect area)
    {
        if (area.IsEmpty || bounds.IsEmpty) return new OverlayShape(new Rect(-1e6, -1e6, 0, 0), new Point(-1e6, -1e6), 0);
        return new OverlayShape(
            new Rect(area.X + bounds.X * area.Width, area.Y + bounds.Y * area.Height, bounds.Width * area.Width, bounds.Height * area.Height),
            new Point(area.X + centre.X * area.Width, area.Y + centre.Y * area.Height), rotation);
    }

    /// <summary>Turns a point clockwise (y points down).</summary>
    public static Point Rotate(Point p, Point centre, double degrees)
    {
        double angle = degrees * Math.PI / 180, cos = Math.Cos(angle), sin = Math.Sin(angle);
        double x = p.X - centre.X, y = p.Y - centre.Y;
        return new Point(centre.X + x * cos - y * sin, centre.Y + x * sin + y * cos);
    }

    /// <summary>Pulls an item (low..high) to the middle or the margins of the picture (start..end) when it's within reach.
    /// Returns how far to move it, and where to show the guide line.</summary>
    public static (double Offset, double? Guide) Snap(double low, double high, double start, double end, double margin, double reach)
    {
        double middle = (start + end) / 2;
        var targets = new (double Offset, double Guide)[]
        {
            (middle - (low + high) / 2, middle),
            (start + margin - low, start + margin),
            (end - margin - high, end - margin),
        };
        (double Offset, double Guide) best = targets.MinBy(t => Math.Abs(t.Offset));
        return Math.Abs(best.Offset) <= reach ? (best.Offset, best.Guide) : (0, null);
    }

    /// <summary>The new size when a corner is dragged: as much larger as the mouse is further from the centre.</summary>
    public static double Resize(double size, Point centre, Point from, Point to)
    {
        double before = (from - centre).Length;
        return before < 1 ? size : Math.Clamp(size * (to - centre).Length / before, 2, 100);
    }

    /// <summary>A free corner for a new item of this size (all in fractions of the picture), as its centre.
    /// Tries the corners in order, then further in along the sides. Never the bottom right, where the Velvet badge is.</summary>
    public static Point FreeSpot(Size size, double aspect, IReadOnlyList<Rect> taken, params Corner[] order)
    {
        double mx = Margin / aspect, my = Margin;
        double x = Math.Min(mx + size.Width / 2, 0.5), y = Math.Min(my + size.Height / 2, 0.5);
        for (int step = 0; step < 3; step++)
        {
            double along = y + step * (size.Height + my);
            if (along > 0.5 && step > 0) break;
            foreach (Corner corner in order)
            {
                var spot = new Point(corner == Corner.TopRight ? 1 - x : x, corner == Corner.BottomLeft ? 1 - along : along);
                var box = new Rect(spot.X - size.Width / 2, spot.Y - size.Height / 2, size.Width, size.Height);
                if (!taken.Any(t => t.IntersectsWith(box))) return spot;
            }
        }
        // All taken: a little beside the first corner, so it can be told apart from what's there.
        double shift = 0.02 * (1 + taken.Count % 6);
        return new Point(order[0] == Corner.TopRight ? 1 - x - shift : x + shift, order[0] == Corner.BottomLeft ? 1 - y - shift : y + shift);
    }
}

internal enum Corner { TopLeft, TopRight, BottomLeft }
