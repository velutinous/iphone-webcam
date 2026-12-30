using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace Velvet.Desktop;

/// <summary>Draws all visible overlays into one see-through picture of the camera's size, on a thread of its own.
/// Draws only when something changed: an update, a new minute or second, or the next picture of a GIF.</summary>
internal sealed class OverlayRenderer : IDisposable
{
    private const double GifRedrawMs = 1000.0 / 15;

    private readonly Func<byte[]?, int, int, bool> _output;
    private readonly object _pendingLock = new(), _outputLock = new();
    private readonly Thread _thread;
    private readonly Dispatcher _dispatcher;
    private bool _disposed;

    // The newest update that isn't drawn yet; older ones are simply replaced.
    private (List<OverlayItem> Items, int Width, int Height)? _pending;

    // Everything below belongs to the renderer's thread.
    private readonly DispatcherTimer _timer;
    private readonly Dictionary<string, Picture> _pictures = new(StringComparer.OrdinalIgnoreCase);
    private Dictionary<OverlayArt.Key, Drawing> _drawings = new();
    private Dispatcher? _reader;
    private List<OverlayItem> _items = new();
    private int _width, _height;
    private RenderTargetBitmap? _target;
    private byte[]? _pixels;
    private bool? _showing;
    // What the clocks and timers in the current picture say.
    private readonly List<(OverlayItem Item, string Text)> _times = new();
    private double _lastGifDraw = double.MinValue;
    private bool _retry;

    /// <summary>An own picture that is in use.</summary>
    private sealed class Picture
    {
        public BitmapSource? Image;
        public PictureFile.Stamp? Stamp;
        /// <summary>The height it was read for, and the height that is needed now.</summary>
        public int Loaded, Wanted;
        public bool Busy, Drawn;
        public double CheckedAt = double.MinValue;
        // The next picture of a GIF is prepared while the current one shows. Only the reader's thread touches Gif itself.
        public GifReader? Gif;
        public BitmapSource? Next;
        public double NextAt, GifEnds;
    }

    /// <summary><paramref name="output"/> is called on the renderer's own thread with premultiplied BGRA (stride = width * 4);
    /// null, 0, 0 = nothing visible. The array is only valid during the call. Returns false if the picture wasn't taken: it's sent
    /// again a second later, and a cover is replaced by one pixel in its colour until then.</summary>
    public OverlayRenderer(Func<byte[]?, int, int, bool> output)
    {
        _output = output;
        _thread = StartThread("Overlays", out _dispatcher);
        _timer = _dispatcher.Invoke(() => new DispatcherTimer(DispatcherPriority.Normal, _dispatcher));
        _timer.Tick += (_, _) => Guard(OnTimer);
        // Loads the fonts and drawing code while there is nothing to do, so the first cover doesn't have to wait for that.
        _dispatcher.BeginInvoke(DispatcherPriority.ApplicationIdle, () => Guard(WarmUp));
    }

    /// <summary>Any thread. Takes copies. The size is the output size of the camera.</summary>
    public void Update(IReadOnlyList<OverlayItem> items, int width, int height)
    {
        var copies = new List<OverlayItem>();
        for (int i = 0; i < (items?.Count ?? 0); i++)
        {
            if (OverlayArt.Clean(items![i]) is { Visible: true } item) copies.Add(item);
        }
        lock (_pendingLock)
        {
            if (_disposed) return;
            bool posted = _pending != null;
            _pending = (copies, width, height);
            if (!posted) _dispatcher.BeginInvoke(DispatcherPriority.Normal, () => Guard(TakeUpdate));
        }
    }

    /// <summary>The item's box before rotation, as fractions of the picture (may stick out). <paramref name="aspect"/> = width / height.</summary>
    public static Rect Bounds(OverlayItem item, double aspect)
    {
        if (OverlayArt.Clean(item) is not { } clean) return new Rect(0.5, 0.5, 0, 0);
        if (clean.FillsPicture) return new Rect(0, 0, 1, 1);
        aspect = OverlayArt.CleanAspect(aspect);
        Size box = OverlayArt.BoxOf(clean, aspect);
        double width = box.Width / (OverlayArt.Height * aspect), height = box.Height / OverlayArt.Height;
        return new Rect(clean.X - width / 2, clean.Y - height / 2, width, height);
    }

    /// <summary>Waits for a running output call; there is none afterwards.</summary>
    public void Dispose()
    {
        lock (_pendingLock)
        {
            _pending = null;
            _disposed = true;
        }
        lock (_outputLock) { }
        _dispatcher.BeginInvokeShutdown(DispatcherPriority.Send);
        if (Thread.CurrentThread != _thread) _thread.Join(3000);
    }

    private static Thread StartThread(string name, out Dispatcher dispatcher)
    {
        Dispatcher? created = null;
        using var ready = new ManualResetEventSlim();
        var thread = new Thread(() =>
        {
            created = Dispatcher.CurrentDispatcher;
            ready.Set();
            Dispatcher.Run();
        }) { IsBackground = true, Name = name };
        thread.SetApartmentState(ApartmentState.STA);
        thread.Start();
        ready.Wait();
        dispatcher = created!;
        return thread;
    }

    /// <summary>An error on this thread would end the whole app, and with it the camera.</summary>
    private static void Guard(Action action)
    {
        try
        {
            action();
        }
        catch (Exception ex)
        {
            Debug.WriteLine("Overlays: " + ex);
        }
    }

    private void TakeUpdate()
    {
        lock (_pendingLock)
        {
            if (_pending is not { } pending) return;
            _pending = null;
            (_items, _width, _height) = pending;
        }
        // The engine takes no more than 4K.
        if (_width < 1 || _height < 1 || _width > 3840 || _height > 2160) _items = new();
        Draw();
        Guard(UpdatePictures);
        Schedule();
    }

    private void OnTimer()
    {
        _timer.Stop();
        double now = Now;
        bool gifDue = _pictures.Values.Any(p => IsDue(p, now)) && now >= _lastGifDraw + GifRedrawMs;
        if (_retry || gifDue || _times.Any(t => OverlayArt.TimeText(t.Item) != t.Text)) Draw();
        Schedule();
    }

    private static double Now => Stopwatch.GetTimestamp() * 1000.0 / Stopwatch.Frequency;

    private static bool IsDue(Picture picture, double now) => picture.Drawn && picture.Next != null && picture.NextAt <= now;

    // ---- Drawing

    private void Draw()
    {
        try
        {
            DrawNow();
        }
        catch (Exception ex)
        {
            Debug.WriteLine("Overlays: " + ex);
            _target = null;
            _retry = true;
            SendPlainCover();
        }
    }

    private void DrawNow()
    {
        _retry = false;
        _times.Clear();
        double now = Now;
        bool gifsMayMove = now >= _lastGifDraw + GifRedrawMs;
        foreach (Picture picture in _pictures.Values)
        {
            if (gifsMayMove && IsDue(picture, now))
            {
                picture.Image = picture.Next;
                picture.Next = null;
                _lastGifDraw = now; // only then, or a GIF would stand still while something is dragged
            }
            picture.Drawn = false;
        }

        // Nothing behind a solid cover can be seen.
        int first = Math.Max(0, _items.FindLastIndex(i => i.Kind == OverlayKind.Cover && i.Opacity == 100));
        var shown = _items.Skip(first).ToList();

        var root = new ContainerVisual();
        double scale = _height / OverlayArt.Height, aspect = shown.Count == 0 ? 1 : (double)_width / _height;
        root.Transform = new ScaleTransform(scale, scale);
        var used = new Dictionary<OverlayArt.Key, Drawing>();
        foreach (OverlayItem item in shown)
        {
            // One that fails must not take the others with it.
            try
            {
                if (LayerOf(item, aspect, used) is { } layer) root.Children.Add(layer);
            }
            catch (Exception ex)
            {
                Debug.WriteLine("Overlay: " + ex);
                if (item.Kind == OverlayKind.Cover) root.Children.Add(PlainCover(item, aspect));
            }
        }
        _drawings = used;

        if (root.Children.Count == 0)
        {
            _target = null;
            _pixels = null;
            if (_showing != false) Send(null, 0, 0);
            _showing = false;
            return;
        }

        Render(root); // if this fails, the last good picture stays
        _showing = true;
        if (Send(_pixels, _width, _height)) return;
        _retry = true;
        SendPlainCover();
    }

    private Layer? LayerOf(OverlayItem item, double aspect, Dictionary<OverlayArt.Key, Drawing> used)
    {
        Drawing? drawing;
        if (item.Kind == OverlayKind.Picture)
        {
            if (!_pictures.TryGetValue(item.File, out Picture? picture) || picture.Image == null) return null;
            picture.Drawn = true;
            Size box = OverlayArt.BoxOf(item, aspect);
            drawing = new ImageDrawing(picture.Image, new Rect(-box.Width / 2, -box.Height / 2, box.Width, box.Height));
        }
        else
        {
            string time = OverlayArt.TimeText(item);
            if (time.Length > 0) _times.Add((item, time));
            OverlayArt.Key key = OverlayArt.KeyOf(item, aspect, time) with { Pixels = item.FillsPicture ? _height : 0 };
            if (!used.TryGetValue(key, out drawing) && !_drawings.TryGetValue(key, out drawing)) drawing = OverlayArt.Create(item, aspect, time, _width, _height);
            used[key] = drawing;
            if (drawing.Bounds.IsEmpty) return null;
        }

        var layer = new Layer { Opacity = item.Opacity / 100.0 };
        if (!item.FillsPicture)
        {
            var place = Matrix.Identity;
            place.Rotate(item.Rotation);
            place.Translate(item.X * OverlayArt.Height * aspect, item.Y * OverlayArt.Height);
            layer.Transform = new MatrixTransform(place);
        }
        using (DrawingContext context = layer.RenderOpen()) context.DrawDrawing(drawing);
        return layer;
    }

    private static Layer PlainCover(OverlayItem item, double aspect)
    {
        var layer = new Layer { Opacity = item.Opacity / 100.0 };
        using DrawingContext context = layer.RenderOpen();
        context.DrawRectangle(new SolidColorBrush(OverlayArt.ColorOf(item.Accent)), null, new Rect(0, 0, OverlayArt.Height * aspect, OverlayArt.Height));
        return layer;
    }

    private void Render(ContainerVisual root)
    {
        if (_target == null || _target.PixelWidth != _width || _target.PixelHeight != _height)
        {
            _target = null;
            _target = new RenderTargetBitmap(_width, _height, 96, 96, PixelFormats.Pbgra32);
        }
        else
        {
            _target.Clear();
        }
        _target.Render(root);
        int size = _width * _height * 4;
        if (_pixels?.Length != size) _pixels = new byte[size];
        _target.CopyPixels(_pixels, _width * 4, 0);
    }

    /// <summary>The last resort when Windows can't draw or the engine can't take a large picture (out of memory):
    /// one pixel in the cover's colour, which the engine stretches over everything. Hiding the camera matters most.</summary>
    private void SendPlainCover()
    {
        if (_items.FindLast(i => i.Kind == OverlayKind.Cover) is not { } cover) return;
        _showing = true;
        Send(PlainPixel(cover), 1, 1);
    }

    /// <summary>A picture of 1 x 1 pixels that hides the camera completely.</summary>
    public static byte[] PlainPixel(OverlayItem cover)
    {
        Color color = OverlayArt.ColorOf(cover.Accent);
        return new byte[] { color.B, color.G, color.R, 255 };
    }

    private bool Send(byte[]? pixels, int width, int height)
    {
        bool taken = false;
        lock (_outputLock)
        {
            if (Volatile.Read(ref _disposed)) return true;
            Guard(() => taken = _output(pixels, width, height));
        }
        return taken;
    }

    private static void WarmUp()
    {
        var item = new OverlayItem { Kind = OverlayKind.Cover, Text = "Velvet", Detail = "Velvet" };
        var layer = new Layer();
        using (DrawingContext context = layer.RenderOpen()) context.DrawDrawing(OverlayArt.Create(item, 16.0 / 9, "", 64, 36));
        new RenderTargetBitmap(64, 36, 96, 96, PixelFormats.Pbgra32).Render(layer);
    }

    private sealed class Layer : DrawingVisual
    {
        public Layer()
        {
            VisualBitmapScalingMode = BitmapScalingMode.HighQuality;
            VisualTextRenderingMode = TextRenderingMode.Grayscale;
            VisualTextHintingMode = TextHintingMode.Animated;
        }
    }

    // ---- When to draw next

    private void Schedule()
    {
        _timer.Stop();
        double now = Now, wait = _retry ? 1000 : double.PositiveInfinity;
        foreach ((OverlayItem item, _) in _times) wait = Math.Min(wait, OverlayArt.TimeLeft(item));
        foreach (Picture picture in _pictures.Values)
        {
            if (!picture.Drawn || picture.Gif == null) continue;
            if (picture.Next != null) wait = Math.Min(wait, Math.Max(picture.NextAt, _lastGifDraw + GifRedrawMs) - now);
            else if (!picture.Busy) PrepareNext(picture);
        }
        if (double.IsInfinity(wait)) return;
        // Looks at the clock now and then, because the PC may sleep or its clock may be set meanwhile.
        _timer.Interval = TimeSpan.FromMilliseconds(Math.Clamp(Math.Ceiling(wait), 1, 10_000));
        _timer.Start();
    }

    // ---- Own pictures: read on another thread, so a slow one never holds up a cover

    private void UpdatePictures()
    {
        var wanted = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
        foreach (OverlayItem item in _items)
        {
            if (item.Kind != OverlayKind.Picture || item.File.Length == 0) continue;
            // In steps, so resizing by mouse doesn't read the file again and again.
            double step = Math.Ceiling(Math.Log2(Math.Max(item.Size / 100 * _height, 16)) * 2) / 2;
            int height = (int)Math.Ceiling(Math.Pow(2, step));
            wanted[item.File] = Math.Max(height, wanted.GetValueOrDefault(item.File));
        }
        foreach (string file in _pictures.Keys.Where(f => !wanted.ContainsKey(f)).ToList()) _pictures.Remove(file);
        foreach ((string file, int height) in wanted)
        {
            if (!_pictures.TryGetValue(file, out Picture? picture)) _pictures[file] = picture = new Picture();
            picture.Wanted = height;
            Check(file, picture);
        }
    }

    /// <summary>Reads the picture if it is new, changed, too small, or much larger than needed.</summary>
    private void Check(string file, Picture picture)
    {
        if (picture.Busy) return; // looked at again when it's done
        // A GIF gets its new size with its next picture.
        bool fits = picture.Gif != null || picture.Loaded >= picture.Wanted && picture.Loaded <= picture.Wanted * 4;
        if (fits && Now - picture.CheckedAt < 2000) return;
        picture.Busy = true;
        int height = picture.Wanted;
        PictureFile.Stamp? old = picture.Stamp;
        Read(() =>
        {
            string path = OverlayPictures.PathOf(file);
            PictureFile.Stamp? stamp = PictureFile.StampOf(path);
            if (stamp != null && stamp == old && fits) return () => picture.CheckedAt = Now;
            GifReader? gif = stamp == null ? null : PictureFile.OpenGif(path);
            BitmapSource? image = null;
            if (gif != null)
            {
                gif.Next();
                image = PictureFile.Shrink(gif.Picture(), height);
                if (gif.Count == 1) gif = null;
            }
            else if (stamp != null)
            {
                image = PictureFile.Load(path, height);
            }
            return () =>
            {
                picture.CheckedAt = Now;
                picture.Stamp = stamp;
                picture.Loaded = height;
                picture.Image = image;
                picture.Gif = gif;
                picture.Next = null;
                picture.GifEnds = 0;
                if (IsUsed(picture)) Draw();
            };
        }, () =>
        {
            picture.Busy = false;
            if (IsUsed(picture) && picture.Wanted != height) Check(file, picture);
        });
    }

    private void PrepareNext(Picture picture)
    {
        GifReader gif = picture.Gif!;
        int height = picture.Wanted;
        double shownAt = _lastGifDraw, ends = picture.GifEnds;
        picture.Busy = true;
        Read(() =>
        {
            if (ends == 0) ends = shownAt + gif.Delay;
            // It was hidden or the PC was busy: carry on from here instead of racing through what was missed.
            if (ends < Now - 500) ends = Now;
            double at;
            int skipped = 0;
            do
            {
                at = ends;
                gif.Next();
                ends += gif.Delay;
            }
            while (ends <= shownAt + GifRedrawMs && ++skipped < 20);
            BitmapSource next = PictureFile.Shrink(gif.Picture(), height);
            return () =>
            {
                picture.Next = next;
                picture.NextAt = at;
                picture.GifEnds = ends;
            };
        }, () => picture.Busy = false);
    }

    private bool IsUsed(Picture picture) => _pictures.ContainsValue(picture);

    /// <summary>Does the slow work on the reader's thread and hands its result back to this one.</summary>
    private void Read(Func<Action> work, Action finished)
    {
        if (_reader == null)
        {
            StartThread("Overlay pictures", out Dispatcher created);
            _reader = created;
            _dispatcher.ShutdownStarted += (_, _) => created.BeginInvokeShutdown(DispatcherPriority.Send);
        }
        _reader.BeginInvoke(DispatcherPriority.Normal, () =>
        {
            Action? apply = null;
            Guard(() => apply = work());
            _dispatcher.BeginInvoke(DispatcherPriority.Normal, () =>
            {
                if (apply != null) Guard(apply);
                Guard(finished);
                Guard(Schedule);
            });
        });
    }
}

/// <summary>What the overlays look like. Everything is laid out for a picture 1080 high and scaled from there, so the same
/// overlay looks the same at every size, and the box for the mouse always agrees with the drawing.</summary>
internal static class OverlayArt
{
    public const double Height = 1080;
    /// <summary>Height of a line of text compared to the font size.</summary>
    private const double LineHeight = 1.3;
    private const int MaxLetters = 300, MaxLines = 12;

    private static readonly FontFamily Font = new("Segoe UI Variable Display, Segoe UI, Segoe UI Emoji, Segoe UI Symbol");
    private static readonly Color OffWhite = Color.FromRgb(0xFB, 0xF4, 0xEF);
    private static readonly Color DefaultAccent = Color.FromRgb(0x7B, 0x23, 0x40);

    /// <summary>Two items with the same key look the same, apart from place, rotation and opacity.</summary>
    public readonly record struct Key(OverlayKind Kind, string Text, string Detail, double Size, string Color, string Accent, bool Box, double Aspect, int Pixels = 0);

    private static readonly Dictionary<Key, Size> Boxes = new();

    // ---- Damaged settings

    /// <summary>A copy with only sensible values; null if there is nothing to show at all.</summary>
    public static OverlayItem? Clean(OverlayItem? item)
    {
        if (item == null || !Enum.IsDefined(item.Kind)) return null;
        OverlayItem clean = item.Clone();
        clean.X = Between(item.X, 0, 1, 0.5);
        clean.Y = Between(item.Y, 0, 1, 0.5);
        clean.Size = Between(item.Size, 2, 100, 20);
        clean.Rotation = double.IsFinite(item.Rotation) ? Math.IEEERemainder(item.Rotation, 360) : 0;
        clean.Opacity = Math.Clamp(item.Opacity, 5, 100);
        clean.Minutes = Math.Clamp(item.Minutes, 1, 60);
        bool oneLine = item.Kind is OverlayKind.NameTag or OverlayKind.Animated;
        clean.Text = CleanText(item.Text, oneLine);
        clean.Detail = CleanText(item.Detail, oneLine);
        clean.File = item.File ?? "";
        clean.Color ??= "";
        clean.Accent ??= "";
        return clean;
    }

    public static double CleanAspect(double aspect) => Between(aspect, 0.1, 10, 16.0 / 9);

    private static double Between(double value, double low, double high, double otherwise) =>
        double.IsFinite(value) ? Math.Clamp(value, low, high) : otherwise;

    private static string CleanText(string? text, bool oneLine)
    {
        if (string.IsNullOrWhiteSpace(text)) return "";
        var clean = new StringBuilder();
        int letters = 0, lines = 1;
        string source = (text.Length > 4000 ? text[..4000] : text).Replace("\r\n", "\n").Trim();
        // Whole letters as people see them, so an emoji is never cut in half.
        TextElementEnumerator elements = StringInfo.GetTextElementEnumerator(source);
        while (elements.MoveNext())
        {
            string letter = elements.GetTextElement();
            if (letter[0] is '\n' or '\r' or '\u2028' or '\u2029' or '\v' or '\f') letter = oneLine ? " " : "\n";
            else if (char.IsControl(letter[0])) letter = " ";
            else if (letter.Length > 32 || letter.EnumerateRunes().Any(r => r == Rune.ReplacementChar)) letter = "\uFFFD";
            if (++letters > MaxLetters || letter == "\n" && ++lines > MaxLines) return clean.ToString().TrimEnd() + "\u2026";
            clean.Append(letter);
        }
        return clean.ToString();
    }

    public static Color ColorOf(string text) => ColorOf(text, DefaultAccent);

    private static Color ColorOf(string text, Color otherwise) =>
        text.Length == 7 && text[0] == '#' && uint.TryParse(text.AsSpan(1), NumberStyles.AllowHexSpecifier, CultureInfo.InvariantCulture, out uint rgb)
            ? Color.FromRgb((byte)(rgb >> 16), (byte)(rgb >> 8), (byte)rgb) : otherwise;

    // ---- Clock and timer

    // Without seconds, even if the user added them to the short format.
    private static readonly string TimeFormat =
        Regex.Replace(CultureInfo.CurrentCulture.DateTimeFormat.ShortTimePattern, @"[^\w\s']?s+", "").Trim() is { Length: > 1 } format ? format : "HH:mm";

    /// <summary>What a clock or timer says right now; "" for everything else.</summary>
    public static string TimeText(OverlayItem item)
    {
        if (item.Kind == OverlayKind.Clock) return DateTime.Now.ToString(TimeFormat, CultureInfo.CurrentCulture);
        if (item.Kind != OverlayKind.Timer) return "";
        int seconds = SecondsShown(item);
        return $"{seconds / 60}:{seconds % 60:00}";
    }

    /// <summary>Milliseconds until <see cref="TimeText"/> changes.</summary>
    public static double TimeLeft(OverlayItem item)
    {
        if (item.Kind == OverlayKind.Clock) return 60_000 - DateTime.Now.TimeOfDay.TotalMilliseconds % 60_000;
        if (item.Kind != OverlayKind.Timer || item.EndsAtUtc == null) return double.PositiveInfinity;
        int seconds = SecondsShown(item);
        return seconds == 0 ? double.PositiveInfinity : Remaining(item).TotalMilliseconds - (seconds - 1) * 1000.0;
    }

    private static int SecondsShown(OverlayItem item) =>
        item.EndsAtUtc == null ? item.Minutes * 60 : (int)Math.Clamp(Math.Ceiling(Remaining(item).TotalSeconds), 0, 3600);

    private static TimeSpan Remaining(OverlayItem item)
    {
        DateTime end = item.EndsAtUtc!.Value;
        return (end.Kind == DateTimeKind.Local ? end.ToUniversalTime() : end) - DateTime.UtcNow;
    }

    // ---- Measuring

    public static Key KeyOf(OverlayItem item, double aspect, string time) =>
        new(item.Kind, time.Length > 0 ? time : item.Text, item.Detail, item.Kind == OverlayKind.Animated ? item.Border : item.Size, item.Color, item.Accent, item.Box, aspect);

    /// <summary>Width and height of an item that doesn't fill the picture. Any thread.</summary>
    public static Size BoxOf(OverlayItem item, double aspect)
    {
        double height = item.Size / 100 * Height;
        if (item.Kind == OverlayKind.Picture)
        {
            // A square for a missing picture, so it can still be picked and removed.
            Size size = PictureFile.SizeOf(OverlayPictures.PathOf(item.File)) ?? new Size(1, 1);
            return new Size(height * size.Width / size.Height, height);
        }
        string time = TimeText(item);
        // Colours make no difference here.
        Key key = KeyOf(item, aspect, time) with { Color = "", Accent = "" };
        lock (Boxes)
        {
            if (Boxes.TryGetValue(key, out Size known)) return known;
        }
        Size box;
        try
        {
            box = item.Kind == OverlayKind.NameTag ? new NameTag(item, aspect, Brushes.White, Brushes.White).Box : new Words(item, aspect, time, Brushes.White).Box;
        }
        catch (Exception)
        {
            box = new Size(height, height);
        }
        lock (Boxes)
        {
            if (Boxes.Count > 200) Boxes.Clear();
            Boxes[key] = box;
        }
        return box;
    }

    /// <summary>Text, clock or timer, centred around 0, 0.</summary>
    private sealed class Words
    {
        public readonly FormattedText? Text;
        public readonly double Em;
        public readonly Size Box;

        public Words(OverlayItem item, double aspect, string time, Brush brush)
        {
            string text = time.Length > 0 ? time : item.Text;
            Em = item.Size / 100 * Height / LineHeight;
            if (text.Length == 0)
            {
                Box = new Size(Em * 2, Em * LineHeight);
                return;
            }
            double padX = item.Box ? 1.1 : 0, padY = item.Box ? 0.36 : 0;
            Text = Fit(text, ref Em, FontWeights.SemiBold, brush, Height * aspect * 0.94, Height * 0.94, padX, padY, TextAlignment.Center);
            Box = new Size(Text.Width + padX * Em, Text.Height + padY * Em);
        }
    }

    /// <summary>A bar with a strip on its left, a name and a smaller line; centred around 0, 0.</summary>
    private sealed class NameTag
    {
        public readonly FormattedText? Name, Detail;
        public readonly double Em, TextLeft, TextTop;
        public readonly Size Box;
        public const double Strip = 0.17;

        public NameTag(OverlayItem item, double aspect, Brush brush, Brush fainter)
        {
            const double left = Strip + 0.52, right = 0.72, top = 0.2;
            double bottom = item.Detail.Length > 0 && item.Text.Length > 0 ? 0.32 : 0.2, limit = Height * aspect * 0.94;
            Em = item.Size / 100 * Height / LineHeight;
            // Keeps the whole tag, not just the name, inside the picture.
            double most = Height * 0.94 / (LineHeight * 1.56 + top + bottom);
            Em = Math.Min(Em, most);
            if (item.Text.Length > 0)
            {
                // A long name gets smaller first, and is cut only after that.
                double width = Make(item.Text, 100, FontWeights.SemiBold, brush, TextAlignment.Left).Width / 100 + left + right;
                Em = Math.Min(Em, Math.Max(limit / width, Em * 0.4));
                Name = OneLine(item.Text, Em, FontWeights.SemiBold, brush, limit - (left + right) * Em);
            }
            if (item.Detail.Length > 0) Detail = OneLine(item.Detail, Em * (Name == null ? 1 : 0.56), FontWeights.Normal, fainter, limit - (left + right) * Em);
            double text = Math.Max(Name?.Width ?? 0, Detail?.Width ?? 0), lines = (Name?.Height ?? 0) + (Detail?.Height ?? 0);
            if (lines == 0) lines = Em * LineHeight;
            Box = new Size(Math.Max(text, Em) + (left + right) * Em, lines + (top + bottom) * Em);
            TextLeft = -Box.Width / 2 + left * Em;
            TextTop = -Box.Height / 2 + top * Em;
        }

        private static FormattedText OneLine(string text, double em, FontWeight weight, Brush brush, double width)
        {
            FormattedText line = Make(text, em, weight, brush, TextAlignment.Left);
            if (line.Width > width)
            {
                line.MaxTextWidth = width;
                line.MaxLineCount = 1;
                line.Trimming = TextTrimming.CharacterEllipsis;
            }
            return line;
        }
    }

    private static FormattedText Make(string text, double em, FontWeight weight, Brush brush, TextAlignment alignment) =>
        new(text, CultureInfo.CurrentUICulture, IsRightToLeft(text) ? FlowDirection.RightToLeft : FlowDirection.LeftToRight,
            new Typeface(Font, FontStyles.Normal, weight, FontStretches.Normal), em, brush, null, TextFormattingMode.Ideal, 1)
        {
            TextAlignment = alignment,
            LineHeight = em * LineHeight,
        };

    /// <summary>Wraps text, and makes it smaller where that isn't enough. The paddings are multiples of the font size.</summary>
    private static FormattedText Fit(string text, ref double em, FontWeight weight, Brush brush, double maxWidth, double maxHeight,
        double padX, double padY, TextAlignment alignment)
    {
        // The longest word should stay in one piece, unless that would make the text tiny.
        double longest = Make(text, 100, weight, brush, alignment).MinWidth / 100;
        em = Math.Min(em, Math.Max(maxWidth / (longest * 1.01 + padX), em / 4));
        while (true)
        {
            FormattedText made = Make(text, em, weight, brush, alignment);
            made.MaxTextWidth = Math.Max(em, maxWidth - padX * em);
            if (made.Height + padY * em <= maxHeight || em < 8) return made;
            em *= 0.94;
        }
    }

    private static bool IsRightToLeft(string text)
    {
        foreach (Rune rune in text.EnumerateRunes())
        {
            // The first real letter decides: Hebrew, Arabic and their relatives, or anything else.
            if (Rune.IsLetter(rune)) return rune.Value is >= 0x590 and <= 0x8FF or >= 0xFB1D and <= 0xFEFC or >= 0x10800 and <= 0x10FFF or >= 0x1E800 and <= 0x1EFFF;
        }
        return false;
    }

    // ---- Drawing. Only on the renderer's thread.

    /// <summary>Draws an item, centred around 0, 0; a frame or cover from 0, 0. Empty if there is nothing to see.
    /// The size is that of the finished picture in pixels.</summary>
    public static Drawing Create(OverlayItem item, double aspect, string time, int width, int height)
    {
        var group = new DrawingGroup();
        Color accent = ColorOf(item.Accent), color = ColorOf(item.Color, Colors.White);
        switch (item.Kind)
        {
            case OverlayKind.Text or OverlayKind.Clock or OverlayKind.Timer:
                DrawWords(group, item, aspect, time, color, accent);
                break;
            case OverlayKind.NameTag:
                DrawNameTag(group, item, aspect, color, accent);
                break;
            case OverlayKind.Frame:
                group.Children.Add(FullPicture(FramePixels(width, height, accent), width, height, aspect));
                break;
            case OverlayKind.Cover:
                group.Children.Add(FullPicture(CoverPixels(width, height, accent), width, height, aspect));
                DrawCoverText(group, item, aspect, color, accent);
                break;
            case OverlayKind.Animated:
                DrawFrameName(group, item, aspect, color);
                break;
        }
        group.Freeze();
        return group;
    }

    private static void DrawWords(DrawingGroup group, OverlayItem item, double aspect, string time, Color color, Color accent)
    {
        if (item.Box) color = Readable(color, accent);
        var words = new Words(item, aspect, time, Solid(color));
        if (words.Text == null) return;
        double em = words.Em;
        if (item.Box)
        {
            AddPanel(group, words.Box, em, 0.36 * em, accent);
            // Capitals and digits sit a little low in their line.
            group.Children.Add(Written(words.Text, 0, -words.Text.Height / 2 - 0.045 * em));
            return;
        }
        Drawing text = Written(words.Text, 0, -words.Text.Height / 2);
        // Light text gets a dark shadow, dark text a light glow.
        bool light = Luminance(color) > 0.18;
        AddShadow(group, text, em, 0.032, light ? 0.72 : 0.8, 0.13, light ? 0.62 : 0.68, light ? 0.025 : 0, light ? Colors.Black : Colors.White);
        group.Children.Add(text);
    }

    private static void DrawNameTag(DrawingGroup group, OverlayItem item, double aspect, Color color, Color accent)
    {
        if (item.Text.Length == 0 && item.Detail.Length == 0) return;
        color = Readable(color, accent);
        var tag = new NameTag(item, aspect, Solid(color), Faint(color, 0.84));
        double em = tag.Em, radius = 0.28 * em;
        AddPanel(group, tag.Box, em, radius, accent);

        var bar = new RectangleGeometry(new Rect(-tag.Box.Width / 2, -tag.Box.Height / 2, tag.Box.Width, tag.Box.Height), radius, radius);
        var strip = new RectangleGeometry(new Rect(-tag.Box.Width / 2, -tag.Box.Height / 2, NameTag.Strip * em, tag.Box.Height));
        Color stripColor = Luminance(accent) > 0.4 ? Mix(accent, Colors.Black, 0.65) : Mix(accent, OffWhite, 0.9);
        group.Children.Add(new GeometryDrawing(Solid(stripColor), null, Geometry.Combine(bar, strip, GeometryCombineMode.Intersect, null, 0.05, ToleranceType.Absolute)));

        if (tag.Name != null) group.Children.Add(Written(tag.Name, tag.TextLeft, tag.TextTop, true));
        if (tag.Detail != null) group.Children.Add(Written(tag.Detail, tag.TextLeft, tag.TextTop + (tag.Name?.Height ?? 0), true));
    }

    /// <summary>A picture that fills everything, one pixel to one pixel.</summary>
    private static DrawingGroup FullPicture(int[] pixels, int width, int height, double aspect)
    {
        BitmapSource picture = BitmapSource.Create(width, height, 96, 96, PixelFormats.Pbgra32, null, pixels, width * 4);
        var group = new DrawingGroup { Children = { new ImageDrawing(picture, new Rect(0, 0, Height * aspect, Height)) } };
        RenderOptions.SetBitmapScalingMode(group, BitmapScalingMode.NearestNeighbor);
        return group;
    }

    // WPF needs up to a second for a gradient over a 4K picture. Done by hand it takes a few milliseconds, and mixing in
    // a little noise avoids the visible steps of dark gradients.

    /// <summary>A border with rounded inner corners, a fine light line and a soft shadow on the picture.</summary>
    private static int[] FramePixels(int width, int height, Color accent)
    {
        const double thickness = 26, radius = 34, line = 3, reach = 48;
        double unit = Height / height, halfWidth = width * unit / 2, halfHeight = Height / 2;
        Color light = Mix(accent, Colors.White, 0.1), dark = Mix(accent, Colors.Black, 0.22), edge = Mix(accent, OffWhite, 0.55);
        var pixels = new int[width * height];
        Parallel.For(0, height, y =>
        {
            double fromMiddleY = Math.Abs((y + 0.5) * unit - halfHeight) - (halfHeight - thickness - radius);
            bool sides = (y + 0.5) * unit > thickness + reach && (height - y - 0.5) * unit > thickness + reach;
            for (int x = 0; x < width; x++)
            {
                // The middle stays empty.
                if (sides && (x + 0.5) * unit > thickness + radius + reach && (width - x - 0.5) * unit > thickness + radius + reach)
                {
                    x = Math.Max(x, width - 2 - (int)((thickness + radius + reach) / unit));
                    continue;
                }
                // How far outside the rounded opening this is; negative inside it.
                double fromMiddleX = Math.Abs((x + 0.5) * unit - halfWidth) - (halfWidth - thickness - radius);
                double outX = Math.Max(fromMiddleX, 0), outY = Math.Max(fromMiddleY, 0);
                double distance = Math.Sqrt(outX * outX + outY * outY) + Math.Min(Math.Max(fromMiddleX, fromMiddleY), 0) - radius;
                double border = Math.Clamp(distance / unit + 0.5, 0, 1), inLine = 1 - Math.Clamp((distance - line) / unit + 0.5, 0, 1);
                double inside = Math.Max(-distance, 0), fade = Math.Max(0, 1 - inside / reach);
                double shadow = (0.18 * Math.Exp(-inside / 4) + 0.2 * Math.Exp(-inside / 16)) * fade;
                double along = ((double)x / width + (double)y / height) / 2;
                double R(byte a, byte b, byte c) => (a + (b - a) * along) * (1 - inLine) + c * inLine;
                pixels[y * width + x] = Pixel(R(light.R, dark.R, edge.R) * border, R(light.G, dark.G, edge.G) * border,
                    R(light.B, dark.B, edge.B) * border, 255 * (border + (1 - border) * shadow), x, y);
            }
        });
        return pixels;
    }

    /// <summary>From a lighter to a darker accent colour, with a soft light behind the words.</summary>
    private static int[] CoverPixels(int width, int height, Color accent)
    {
        Color light = Mix(accent, Colors.White, 0.08), dark = Mix(accent, Colors.Black, Luminance(accent) > 0.3 ? 0.24 : 0.5), glow = Mix(accent, Colors.White, 0.22);
        var pixels = new int[width * height];
        Parallel.For(0, height, y =>
        {
            double down = (y + 0.5) / height;
            for (int x = 0; x < width; x++)
            {
                double across = (x + 0.5) / width, along = (across + down) / 2;
                double glowX = (across - 0.5) / 0.62, glowY = (down - 0.42) / 0.75;
                double near = Math.Max(0, 1 - Math.Sqrt(glowX * glowX + glowY * glowY));
                // Rounded off, so the light has no visible tip or rim.
                near = near * near * (3 - 2 * near) * 0.45;
                double R(byte a, byte b, byte c) { double color = a + (b - a) * along; return color + (c - color) * near; }
                pixels[y * width + x] = Pixel(R(light.R, dark.R, glow.R), R(light.G, dark.G, glow.G), R(light.B, dark.B, glow.B), 255, x, y);
            }
        });
        return pixels;
    }

    /// <summary>Premultiplied BGRA from 0..255 values, rounded up or down by a fixed fine pattern.</summary>
    private static int Pixel(double red, double green, double blue, double alpha, int x, int y)
    {
        double noise = 52.9829189 * ((0.06711056 * x + 0.00583715 * y) % 1) % 1;
        int a = (int)Math.Min(alpha + noise, 255);
        return a << 24 | Math.Min((int)(red + noise), a) << 16 | Math.Min((int)(green + noise), a) << 8 | Math.Min((int)(blue + noise), a);
    }

    private static void DrawCoverText(DrawingGroup group, OverlayItem item, double aspect, Color color, Color accent)
    {
        double width = Height * aspect;
        color = Readable(color, accent);
        FormattedText? title = null, detail = null;
        double em = 132, small = 50;
        if (item.Text.Length > 0) title = Fit(item.Text, ref em, FontWeights.SemiBold, Solid(color), width * 0.84, Height * 0.56, 0, 0, TextAlignment.Center);
        else small = 72;
        if (item.Detail.Length > 0) detail = Fit(item.Detail, ref small, FontWeights.Normal, Faint(color, 0.8), width * 0.72, Height * 0.24, 0, 0, TextAlignment.Center);
        double gap = title != null && detail != null ? 18 : 0;
        double top = (Height - (title?.Height ?? 0) - gap - (detail?.Height ?? 0)) / 2 - 10;
        var place = new TranslateTransform(width / 2, 0);
        if (title != null) group.Children.Add(new DrawingGroup { Children = { Written(title, 0, top) }, Transform = place });
        if (detail != null)
        {
            Drawing written = Written(detail, 0, top + (title?.Height ?? 0) + gap);
            group.Children.Add(new DrawingGroup { Children = { written }, Transform = place });
        }
    }

    /// <summary>The name on the bar of an animated frame. The engine draws the frame and the bar (AnimatedFrame.h), so the
    /// numbers for its place must match.</summary>
    private static void DrawFrameName(DrawingGroup group, OverlayItem item, double aspect, Color color)
    {
        if (item.Text.Length == 0) return;
        double border = item.Border / 100.0, em = 0.05 * Height, width = 0.8 * (0.6 + 0.4 * border) - 0.2;
        FormattedText name = Fit(item.Text, ref em, FontWeights.Bold, Solid(Readable(color, Colors.Black)), width * Height, 0.075 * Height, 0, 0, TextAlignment.Center);
        double middle = Height * (1 - 0.062 * border - 0.038);
        group.Children.Add(new DrawingGroup
        {
            Children = { Written(name, 0, middle - name.Height / 2) },
            Transform = new TranslateTransform(Height * aspect / 2, 0),
        });
    }

    /// <summary>A rounded box around 0, 0 with a soft shadow.</summary>
    private static void AddPanel(DrawingGroup group, Size size, double em, double radius, Color accent)
    {
        var rect = new Rect(-size.Width / 2, -size.Height / 2, size.Width, size.Height);
        var panel = new GeometryDrawing(Gradient(accent, 0.07, 0.12), null, new RectangleGeometry(rect, radius, radius));
        AddShadow(group, panel, em, 0.05, 0.22, 0.2, 0.34, 0.07, Colors.Black);
        group.Children.Add(panel);
        // A fine light edge lifts it off a dark picture.
        double line = 0.022 * em;
        rect.Inflate(-line / 2, -line / 2);
        var edge = new Pen(Solid(Color.FromArgb(38, 255, 255, 255)), line);
        group.Children.Add(new GeometryDrawing(null, edge, new RectangleGeometry(rect, radius - line / 2, radius - line / 2)));
    }

    /// <summary>Text at a place, with coloured emoji. <paramref name="left"/> is the middle of centred text.</summary>
    private static Drawing Written(FormattedText text, double left, double top, bool fromLeft = false)
    {
        var group = new DrawingGroup();
        using (DrawingContext context = group.Open())
        {
            if (!fromLeft) left -= text.MaxTextWidth / 2;
            // Without a width of its own, text from right to left is placed by its right edge.
            else if (text.FlowDirection == FlowDirection.RightToLeft && text.MaxTextWidth == 0) left += text.Width;
            context.DrawText(text, new Point(left, top));
        }
        ColorEmoji.Apply(group);
        return group;
    }

    /// <summary>A tight and a wide shadow in one picture; blurs and offset are multiples of <paramref name="em"/>.</summary>
    private static void AddShadow(DrawingGroup group, Drawing of, double em, double tight, double tightStrength,
        double wide, double wideStrength, double offset, Color color)
    {
        Rect area = of.Bounds;
        if (area.IsEmpty || !double.IsFinite(area.Width * area.Height)) return;
        double reach = wide * em * 3;
        area.Inflate(reach, reach);
        // A blur needs few pixels.
        double scale = Math.Min(2.2 / (tight * em), Math.Sqrt(700_000 / (area.Width * area.Height)));
        int width = Math.Max(1, (int)Math.Ceiling(area.Width * scale)), height = Math.Max(1, (int)Math.Ceiling(area.Height * scale));

        var visual = new DrawingVisual { Transform = new MatrixTransform(scale, 0, 0, scale, -area.X * scale, -area.Y * scale) };
        using (DrawingContext context = visual.RenderOpen()) context.DrawDrawing(of);
        var target = new RenderTargetBitmap(width, height, 96, 96, PixelFormats.Pbgra32);
        target.Render(visual);
        var pixels = new byte[width * height * 4];
        target.CopyPixels(pixels, width * 4, 0);

        var near = new float[width * height];
        for (int i = 0; i < near.Length; i++) near[i] = pixels[i * 4 + 3] / 255f;
        var far = (float[])near.Clone();
        Blur(near, width, height, tight * em * scale);
        Blur(far, width, height, wide * em * scale);
        for (int i = 0; i < near.Length; i++)
        {
            double alpha = 1 - (1 - near[i] * tightStrength) * (1 - far[i] * wideStrength);
            pixels[i * 4] = (byte)(color.B * alpha + 0.5);
            pixels[i * 4 + 1] = (byte)(color.G * alpha + 0.5);
            pixels[i * 4 + 2] = (byte)(color.R * alpha + 0.5);
            pixels[i * 4 + 3] = (byte)(255 * alpha + 0.5);
        }
        BitmapSource shadow = BitmapSource.Create(width, height, 96, 96, PixelFormats.Pbgra32, null, pixels, width * 4);
        var soft = new DrawingGroup { Children = { new ImageDrawing(shadow, new Rect(area.X, area.Y + offset * em, width / scale, height / scale)) } };
        RenderOptions.SetBitmapScalingMode(soft, BitmapScalingMode.Linear);
        group.Children.Add(soft);
    }

    /// <summary>Three box blurs in a row look like a real (Gaussian) one. The outside repeats the edge.</summary>
    private static void Blur(float[] values, int width, int height, double sigma)
    {
        int radius = (int)Math.Round((Math.Sqrt(4 * sigma * sigma + 1) - 1) / 2);
        if (radius < 1) return;
        var line = new float[Math.Max(width, height)];
        for (int pass = 0; pass < 3; pass++)
        {
            for (int y = 0; y < height; y++) BlurLine(values, y * width, 1, width, radius, line);
            for (int x = 0; x < width; x++) BlurLine(values, x, width, height, radius, line);
        }
    }

    private static void BlurLine(float[] values, int start, int step, int count, int radius, float[] line)
    {
        for (int i = 0; i < count; i++) line[i] = values[start + i * step];
        double sum = 0;
        for (int i = -radius; i <= radius; i++) sum += line[Math.Clamp(i, 0, count - 1)];
        for (int i = 0; i < count; i++)
        {
            values[start + i * step] = (float)(sum / (2 * radius + 1));
            sum += line[Math.Min(i + radius + 1, count - 1)] - line[Math.Max(i - radius, 0)];
        }
    }

    // ---- Colours

    private static Brush Solid(Color color)
    {
        var brush = new SolidColorBrush(color);
        brush.Freeze();
        return brush;
    }

    /// <summary>See-through by colour. The same by the opacity of a drawing takes WPF several times as long.</summary>
    private static Brush Faint(Color color, double opacity) => Solid(Color.FromArgb((byte)(255 * opacity), color.R, color.G, color.B));

    /// <summary>From a little lighter at the top left to a little darker at the bottom right.</summary>
    private static Brush Gradient(Color color, double lighter, double darker)
    {
        var brush = new LinearGradientBrush(Mix(color, Colors.White, lighter), Mix(color, Colors.Black, darker), new Point(0, 0), new Point(1, 1));
        brush.Freeze();
        return brush;
    }

    private static Color Mix(Color a, Color b, double part)
    {
        byte One(byte from, byte to) => (byte)Math.Round(from + (to - from) * part);
        return Color.FromRgb(One(a.R, b.R), One(a.G, b.G), One(a.B, b.B));
    }

    /// <summary>White is what the user gets without choosing: on a bright box it turns dark. A chosen colour stays.</summary>
    private static Color Readable(Color text, Color behind) =>
        text == Colors.White && 1.05 / (Luminance(behind) + 0.05) < 2.8 ? Mix(behind, Colors.Black, 0.86) : text;

    /// <summary>Brightness as the eye sees it, 0..1 (WCAG).</summary>
    private static double Luminance(Color color)
    {
        static double One(byte value) => value <= 10 ? value / 3294.6 : Math.Pow((value / 255.0 + 0.055) / 1.055, 2.4);
        return 0.2126 * One(color.R) + 0.7152 * One(color.G) + 0.0722 * One(color.B);
    }
}

/// <summary>WPF draws emoji as black and white outlines. The font also holds them as layers of flat colours; this puts those in.</summary>
internal static class ColorEmoji
{
    private sealed record Layers(Dictionary<ushort, (int First, int Count)> Glyphs, (ushort Glyph, ushort Color)[] All, Brush[] Colors);

    private static readonly Lazy<Layers?> Font = new(Load);

    public static void Apply(DrawingGroup group)
    {
        for (int i = 0; i < group.Children.Count; i++)
        {
            if (group.Children[i] is DrawingGroup inner)
            {
                Apply(inner);
            }
            else if (group.Children[i] is GlyphRunDrawing { GlyphRun: { } run } drawing && IsEmojiFont(run.GlyphTypeface) && Font.Value is { } font)
            {
                group.Children[i] = Colored(run, drawing.ForegroundBrush, font);
            }
        }
    }

    private static bool IsEmojiFont(GlyphTypeface font) => font.FontUri.IsFile && Path.GetFileName(font.FontUri.LocalPath).Equals("seguiemj.ttf", StringComparison.OrdinalIgnoreCase);

    private static DrawingGroup Colored(GlyphRun run, Brush text, Layers font)
    {
        var group = new DrawingGroup();
        bool leftwards = (run.BidiLevel & 1) != 0;
        double x = run.BaselineOrigin.X;
        for (int i = 0; i < run.GlyphIndices.Count; i++)
        {
            double advance = run.AdvanceWidths[i];
            if (leftwards) x -= advance;
            Point offset = run.GlyphOffsets is { Count: > 0 } offsets ? offsets[i] : default;
            var origin = new Point(x + (leftwards ? -offset.X : offset.X), run.BaselineOrigin.Y - offset.Y);
            if (!leftwards) x += advance;

            void Add(ushort glyph, Brush brush) => group.Children.Add(new GlyphRunDrawing(brush, new GlyphRun(run.GlyphTypeface, 0, false,
                run.FontRenderingEmSize, 1, new[] { glyph }, origin, new[] { advance }, null, null, null, null, null, null)));

            if (!font.Glyphs.TryGetValue(run.GlyphIndices[i], out var layers))
            {
                Add(run.GlyphIndices[i], text);
                continue;
            }
            for (int n = layers.First; n < layers.First + layers.Count; n++)
            {
                Add(font.All[n].Glyph, font.All[n].Color < font.Colors.Length ? font.Colors[font.All[n].Color] : text);
            }
        }
        return group;
    }

    /// <summary>Reads the tables COLR (version 0 part) and CPAL.</summary>
    private static Layers? Load()
    {
        try
        {
            string path = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Fonts), "seguiemj.ttf");
            using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete);
            byte[] Bytes(long at, int count)
            {
                var data = new byte[count];
                stream.Position = at;
                stream.ReadExactly(data);
                return data;
            }
            static ushort Word(byte[] data, int at) => (ushort)(data[at] << 8 | data[at + 1]);
            static uint Long(byte[] data, int at) => (uint)Word(data, at) << 16 | Word(data, at + 2);

            byte[] tables = Bytes(0, 12 + 16 * Word(Bytes(4, 2), 0));
            long colr = 0, cpal = 0;
            for (int at = 12; at < tables.Length; at += 16)
            {
                string name = Encoding.ASCII.GetString(tables, at, 4);
                if (name == "COLR") colr = Long(tables, at + 8);
                if (name == "CPAL") cpal = Long(tables, at + 8);
            }
            if (colr == 0 || cpal == 0) return null;

            byte[] head = Bytes(colr, 14);
            byte[] glyphs = Bytes(colr + Long(head, 4), Word(head, 2) * 6), layers = Bytes(colr + Long(head, 8), Word(head, 12) * 4);
            var first = new Dictionary<ushort, (int, int)>();
            var all = new (ushort, ushort)[layers.Length / 4];
            for (int i = 0; i < all.Length; i++) all[i] = (Word(layers, i * 4), Word(layers, i * 4 + 2));
            for (int at = 0; at < glyphs.Length; at += 6)
            {
                int start = Word(glyphs, at + 2), count = Word(glyphs, at + 4);
                if (start + count <= all.Length) first[Word(glyphs, at)] = (start, count);
            }

            head = Bytes(cpal, 14);
            byte[] colors = Bytes(cpal + Long(head, 8) + Word(head, 12) * 4, Word(head, 2) * 4);
            var brushes = new Brush[colors.Length / 4];
            for (int i = 0; i < brushes.Length; i++)
            {
                brushes[i] = new SolidColorBrush(Color.FromArgb(colors[i * 4 + 3], colors[i * 4 + 2], colors[i * 4 + 1], colors[i * 4]));
                brushes[i].Freeze();
            }
            return first.Count == 0 ? null : new Layers(first, all, brushes);
        }
        catch (Exception)
        {
            return null; // outlines, then
        }
    }
}
