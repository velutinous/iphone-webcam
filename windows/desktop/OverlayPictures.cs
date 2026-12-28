using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace Velvet.Desktop;

/// <summary>Velvet's own copies of the pictures used as overlays.</summary>
internal static class OverlayPictures
{
    private const long MaxFileBytes = 60_000_000;
    private static readonly string[] Extensions = { ".png", ".jpg", ".jpeg", ".bmp", ".gif", ".webp", ".tif", ".tiff", ".heic" };

    public static bool IsPicture(string path) => Extensions.Contains(Path.GetExtension(path), StringComparer.OrdinalIgnoreCase);

    /// <summary>Copies a picture into Velvet's folder, so it keeps working if the original is moved.
    /// Returns the file name for <see cref="OverlayItem.File"/>, or null and what's wrong with the file.
    /// Slow for large pictures; any thread.</summary>
    public static string? Import(string path, out string? error)
    {
        error = Check(path);
        if (error != null) return null;
        lock (ImportLock) return CopyIn(path, out error);
    }

    private static readonly object ImportLock = new();

    private static string? CopyIn(string path, out string? error)
    {
        error = null;
        try
        {
            string folder = Settings.OverlaysFolder;
            Directory.CreateDirectory(folder);
            string name = Path.GetFileNameWithoutExtension(path), extension = Path.GetExtension(path);
            string target = Path.Combine(folder, name + extension);
            // A different picture with the same name gets a number; the same picture is reused.
            for (int n = 2; File.Exists(target) && !FilterItem.SameContent(path, target); n++)
            {
                target = Path.Combine(folder, $"{name} ({n}){extension}");
            }
            if (!File.Exists(target)) Copy(path, target);
            return Path.GetFileName(target);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            error = "The picture couldn't be copied: " + ex.Message;
            return null;
        }
    }

    /// <summary>Only the file name counts, so a settings file can't point outside the folder.</summary>
    public static string PathOf(string file) => Path.Combine(Settings.OverlaysFolder, Path.GetFileName(file ?? ""));

    /// <summary>Removes the copies that no item uses.</summary>
    public static void DeleteUnused(IEnumerable<OverlayItem> items)
    {
        if (items == null || Settings.OverlaysLost) return;
        try
        {
            var used = items.Where(i => i != null).Select(i => Path.GetFileName(i.File ?? "")).ToHashSet(StringComparer.OrdinalIgnoreCase);
            if (!Directory.Exists(Settings.OverlaysFolder)) return;
            foreach (string path in Directory.GetFiles(Settings.OverlaysFolder).Where(IsPicture))
            {
                if (used.Contains(Path.GetFileName(path))) continue;
                try
                {
                    File.Delete(path);
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
                {
                    // Still in use or protected: it goes next time.
                }
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            // Nothing lost but a little space.
        }
    }

    private static string? Check(string path)
    {
        if (!IsPicture(path)) return "Please use a PNG, JPEG or GIF picture.";
        try
        {
            var file = new FileInfo(path);
            if (!file.Exists) return "The picture wasn't found.";
            if (file.Length > MaxFileBytes) return $"The picture is too large. Please use a file under {MaxFileBytes / 1_000_000} MB.";
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            return "The picture couldn't be opened: " + ex.Message;
        }
        if (PictureFile.SizeOf(path) is not { } size) return "Windows can't open this as a picture. Try a PNG or JPEG file.";
        if (!PictureFile.IsSensible(size)) return "The picture is too large. Please use a smaller one.";
        // Reads it once, because a damaged file would otherwise only show up as an overlay that never appears.
        return PictureFile.Load(path, 64) == null ? "The picture is damaged or can't be read." : null;
    }

    private static void Copy(string path, string target)
    {
        try
        {
            File.Copy(path, target);
            // A read-only original must not make a copy that can't be removed.
            File.SetAttributes(target, FileAttributes.Normal);
        }
        catch
        {
            // Half a picture (a full disk) must not stay behind.
            try { File.Delete(target); } catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
            throw;
        }
    }
}

/// <summary>Reads pictures at the size they are needed. Any thread; nothing here throws for a bad file.</summary>
internal static class PictureFile
{
    // Phones make photos of up to 108 megapixels in one piece.
    private const double MaxPixels = 120_000_000;
    // An interlaced PNG has to be unpacked completely before it can be made smaller.
    private const double MaxInterlacedPixels = 30_000_000;
    private const double MaxDecodedPixels = 3840 * 2160 * 1.25;

    /// <summary>Changes whenever the file does.</summary>
    public readonly record struct Stamp(DateTime Written, long Length);

    private sealed record Known(Stamp Stamp, Size? Size, long CheckedAt);
    private static readonly ConcurrentDictionary<string, Known> Sizes = new(StringComparer.OrdinalIgnoreCase);

    public static Stamp? StampOf(string path)
    {
        try
        {
            var file = new FileInfo(path);
            return file.Exists ? new Stamp(file.LastWriteTimeUtc, file.Length) : null;
        }
        catch (Exception)
        {
            return null;
        }
    }

    /// <summary>Width and height in pixels, the right way up; null if it isn't a picture. Cheap enough for every mouse move.</summary>
    public static Size? SizeOf(string path)
    {
        long now = Environment.TickCount64;
        if (Sizes.TryGetValue(path, out Known? known) && now - known.CheckedAt < 1000) return known.Size;
        Stamp? stamp = StampOf(path);
        if (stamp == null)
        {
            Sizes.TryRemove(path, out _);
            return null;
        }
        if (known?.Stamp != stamp)
        {
            if (Sizes.Count > 500) Sizes.Clear();
            known = new Known(stamp.Value, ReadSize(path), now);
        }
        Sizes[path] = known! with { CheckedAt = now };
        return known.Size;
    }

    public static bool IsSensible(Size size) => size.Width >= 1 && size.Height >= 1 && size.Width * size.Height <= MaxPixels;

    /// <summary>The picture, the right way up and shrunk to about this height (never enlarged); null if it can't be read.</summary>
    public static BitmapSource? Load(string path, int height)
    {
        if (SizeOf(path) is not { } size || !IsSensible(size)) return null;
        double scale = Math.Min(1, height / size.Height);
        scale = Math.Min(scale, Math.Sqrt(MaxDecodedPixels / (size.Width * size.Height)));
        try
        {
            return Load(path, scale, BitmapCreateOptions.None);
        }
        catch (Exception)
        {
            try
            {
                // Some pictures carry a broken colour profile.
                return Load(path, scale, BitmapCreateOptions.IgnoreColorProfile);
            }
            catch (Exception)
            {
                return null;
            }
        }
    }

    /// <summary>The reader for a moving GIF; null for everything else, also for a GIF that is too large to play.</summary>
    public static GifReader? OpenGif(string path)
    {
        try
        {
            using FileStream stream = Open(path);
            if (stream.Length > 64_000_000 || GifSize(stream) == null) return null;
            stream.Position = 0;
            var data = new byte[stream.Length];
            stream.ReadExactly(data);
            return GifReader.Open(data);
        }
        catch (Exception)
        {
            return null;
        }
    }

    /// <summary>Shrinks a finished picture if that saves a lot, and makes it usable on every thread.</summary>
    public static BitmapSource Shrink(BitmapSource source, int height)
    {
        double scale = (double)height / source.PixelHeight;
        if (scale < 0.8)
        {
            // Never less than one pixel each way.
            var small = new TransformedBitmap(source, new ScaleTransform(
                Math.Max(scale, 1.0 / source.PixelWidth), Math.Max(scale, 1.0 / source.PixelHeight)));
            source = new CachedBitmap(small, BitmapCreateOptions.None, BitmapCacheOption.OnLoad);
        }
        source.Freeze();
        return source;
    }

    // Others may delete or replace the file meanwhile.
    private static FileStream Open(string path) => new(path, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete);

    private static Size? ReadSize(string path)
    {
        try
        {
            using FileStream stream = Open(path);
            if (GifSize(stream) is { } gif) return gif;
            bool interlaced = IsInterlacedPng(stream);
            stream.Position = 0;
            BitmapFrame frame = BitmapDecoder.Create(stream, BitmapCreateOptions.DelayCreation | BitmapCreateOptions.IgnoreColorProfile, BitmapCacheOption.None).Frames[0];
            var size = new Size(frame.PixelWidth, frame.PixelHeight);
            if (size.Width < 1 || size.Height < 1 || interlaced && size.Width * size.Height > MaxInterlacedPixels) return null;
            return Turn(frame).Sideways ? new Size(size.Height, size.Width) : size;
        }
        catch (Exception)
        {
            return null;
        }
    }

    private static Size? GifSize(Stream stream)
    {
        Span<byte> head = stackalloc byte[10];
        stream.Position = 0;
        if (stream.ReadAtLeast(head, 10, false) < 10 || !head[..4].SequenceEqual("GIF8"u8)) return null;
        int width = head[6] | head[7] << 8, height = head[8] | head[9] << 8;
        return width > 0 && height > 0 ? new Size(width, height) : null;
    }

    private static bool IsInterlacedPng(Stream stream)
    {
        Span<byte> head = stackalloc byte[29];
        stream.Position = 0;
        return stream.ReadAtLeast(head, 29, false) == 29 && head[1..4].SequenceEqual("PNG"u8) && head[28] != 0;
    }

    private static BitmapSource Load(string path, double scale, BitmapCreateOptions options)
    {
        using FileStream stream = Open(path);
        BitmapFrame frame = BitmapDecoder.Create(stream, BitmapCreateOptions.DelayCreation | BitmapCreateOptions.IgnoreColorProfile, BitmapCacheOption.None).Frames[0];
        (int angle, bool mirrored, _) = Turn(frame);
        int width = frame.PixelWidth, height = frame.PixelHeight;

        stream.Position = 0;
        var image = new BitmapImage();
        image.BeginInit();
        image.CacheOption = BitmapCacheOption.OnLoad;
        image.CreateOptions = options;
        if (scale < 1)
        {
            // Lets Windows shrink while it reads, so the full size is never in memory.
            image.DecodePixelWidth = Math.Max(1, (int)Math.Round(width * scale));
            image.DecodePixelHeight = Math.Max(1, (int)Math.Round(height * scale));
        }
        image.StreamSource = stream;
        image.EndInit();

        BitmapSource source = image;
        if (source.Format != PixelFormats.Pbgra32) source = new FormatConvertedBitmap(source, PixelFormats.Pbgra32, null, 0);
        if (mirrored) source = new TransformedBitmap(source, new ScaleTransform(-1, 1));
        if (angle != 0) source = new TransformedBitmap(source, new RotateTransform(angle));
        if (source != image) source = new CachedBitmap(source, BitmapCreateOptions.None, BitmapCacheOption.OnLoad);
        source.Freeze();
        return source;
    }

    /// <summary>Photos taken with a turned phone say so in their metadata.</summary>
    private static (int Angle, bool Mirrored, bool Sideways) Turn(BitmapFrame frame)
    {
        ushort value = 1;
        try
        {
            if (frame.Metadata is BitmapMetadata metadata && metadata.GetQuery("System.Photo.Orientation") is ushort found) value = found;
        }
        catch (Exception)
        {
            // Many kinds of files have no such note.
        }
        return value switch
        {
            2 => (0, true, false),
            3 => (180, false, false),
            4 => (180, true, false),
            5 => (270, true, true),
            6 => (90, false, true),
            7 => (90, true, true),
            8 => (270, false, true),
            _ => (0, false, false),
        };
    }
}

/// <summary>Unpacks a GIF one picture after the other, so a long one needs no more memory than a short one.
/// Damage ends the GIF early instead of failing.</summary>
internal sealed class GifReader
{
    private const int MaxPixels = 4_000_000, MaxFrames = 10_000;

    private readonly record struct Frame(int Left, int Top, int Width, int Height, int Colours, int ColourCount, bool Interlaced,
        int Data, int Delay, int Disposal, int Transparent);

    private readonly byte[] _file;
    private readonly List<Frame> _frames = new();
    private readonly int[] _canvas;
    private int[]? _saved;
    private int _index = -1;
    private readonly short[] _prefix = new short[4096];
    private readonly byte[] _suffix = new byte[4096], _stack = new byte[4097];

    public int Width { get; }
    public int Height { get; }
    public int Count => _frames.Count;
    /// <summary>How long the current picture stays, in milliseconds.</summary>
    public int Delay => _frames[_index].Delay;

    public static GifReader? Open(byte[] file)
    {
        if (file.Length < 13) return null;
        int width = file[6] | file[7] << 8, height = file[8] | file[9] << 8;
        if (width == 0 || height == 0 || (long)width * height > MaxPixels) return null;
        var reader = new GifReader(file, width, height);
        try
        {
            reader.FindFrames();
        }
        catch (IndexOutOfRangeException)
        {
            // Cut off: play what is there.
        }
        return reader.Count > 0 ? reader : null;
    }

    private GifReader(byte[] file, int width, int height)
    {
        _file = file;
        Width = width;
        Height = height;
        _canvas = new int[width * height];
    }

    /// <summary>Unpacks the next picture, starting over after the last one.</summary>
    public void Next()
    {
        if (_index >= 0) Leave(_frames[_index]);
        _index = (_index + 1) % _frames.Count;
        if (_index == 0) Array.Clear(_canvas);
        Frame frame = _frames[_index];
        if (frame.Disposal == 3) _canvas.CopyTo(_saved ??= new int[_canvas.Length], 0);
        try
        {
            Unpack(frame);
        }
        catch (IndexOutOfRangeException)
        {
            // Cut off in the middle: keep the part that is there.
        }
    }

    /// <summary>The current picture.</summary>
    public BitmapSource Picture() => BitmapSource.Create(Width, Height, 96, 96, PixelFormats.Pbgra32, null, _canvas, Width * 4);

    private void Leave(Frame frame)
    {
        if (frame.Disposal == 3 && _saved != null) _saved.CopyTo(_canvas, 0);
        if (frame.Disposal != 2) return;
        int width = Math.Min(frame.Width, Width - frame.Left);
        if (width <= 0) return;
        for (int y = frame.Top; y < Math.Min(Height, frame.Top + frame.Height); y++) Array.Clear(_canvas, y * Width + frame.Left, width);
    }

    private void FindFrames()
    {
        int Word(int at) => _file[at] | _file[at + 1] << 8;
        int position = 13, shared = 0, sharedCount = 0;
        if ((_file[10] & 0x80) != 0)
        {
            shared = position;
            sharedCount = 2 << (_file[10] & 7);
            position += sharedCount * 3;
        }
        int delay = 100, disposal = 0, transparent = -1;
        while (_frames.Count < MaxFrames)
        {
            byte kind = _file[position++];
            if (kind == 0x21)
            {
                if (_file[position++] == 0xF9 && _file[position] >= 4)
                {
                    int flags = _file[position + 1];
                    disposal = flags >> 2 & 7;
                    delay = Word(position + 2) * 10;
                    // Like in every browser: no delay at all means "normal speed".
                    if (delay <= 10) delay = 100;
                    transparent = (flags & 1) != 0 ? _file[position + 4] : -1;
                }
                Skip(ref position);
            }
            else if (kind == 0x2C)
            {
                int left = Word(position), top = Word(position + 2), width = Word(position + 4), height = Word(position + 6), flags = _file[position + 8];
                position += 9;
                int colours = shared, count = sharedCount;
                if ((flags & 0x80) != 0)
                {
                    colours = position;
                    count = 2 << (flags & 7);
                    position += count * 3;
                }
                int data = position++;
                // Counted before its end is found, so the last picture of a cut-off file still shows as far as it goes.
                if (position < _file.Length) _frames.Add(new Frame(left, top, width, height, colours, count, (flags & 0x40) != 0, data, delay, disposal, transparent));
                Skip(ref position);
                delay = 100;
                disposal = 0;
                transparent = -1;
            }
            else if (kind != 0)
            {
                return; // the end, or damage
            }
        }
    }

    private void Skip(ref int position)
    {
        for (int length; (length = _file[position++]) != 0;) position += length;
    }

    private void Unpack(Frame frame)
    {
        int minimum = _file[frame.Data];
        if (minimum is < 1 or > 8 || frame.Width == 0 || frame.Height == 0 || (long)frame.Width * frame.Height > MaxPixels) return;

        var colours = new int[256];
        for (int i = 0; i < frame.ColourCount; i++)
        {
            int at = frame.Colours + i * 3;
            colours[i] = 255 << 24 | _file[at] << 16 | _file[at + 1] << 8 | _file[at + 2];
        }

        int clear = 1 << minimum, end = clear + 1, next = end + 1, size = minimum + 1, previous = -1;
        for (int i = 0; i < clear; i++)
        {
            _prefix[i] = -1;
            _suffix[i] = (byte)i;
        }
        int position = frame.Data + 1, block = _file[position++], bits = 0, bitCount = 0;
        int x = 0, y = 0, pass = 0;
        byte first = 0;
        while (true)
        {
            while (bitCount < size)
            {
                if (block == 0 && (block = _file[position++]) == 0) return;
                bits |= _file[position++] << bitCount;
                bitCount += 8;
                block--;
                if (block == 0 && (block = _file[position++]) == 0 && bitCount < size) return;
            }
            int code = bits & (1 << size) - 1;
            bits >>= size;
            bitCount -= size;

            if (code == end) return;
            if (code == clear)
            {
                next = end + 1;
                size = minimum + 1;
                previous = -1;
                continue;
            }
            if (code > next || code == next && previous < 0) return; // damaged

            int depth = 0, walk = code;
            if (code == next)
            {
                _stack[depth++] = first;
                walk = previous;
            }
            for (; walk >= 0 && depth < _stack.Length; walk = _prefix[walk]) _stack[depth++] = _suffix[walk];
            first = _stack[depth - 1];
            if (previous >= 0 && next < 4096)
            {
                _prefix[next] = (short)previous;
                _suffix[next++] = first;
                if (next == 1 << size && size < 12) size++;
            }
            previous = code;

            while (depth > 0)
            {
                byte colour = _stack[--depth];
                int toX = frame.Left + x, toY = frame.Top + y;
                if (colour != frame.Transparent && toX < Width && toY < Height) _canvas[toY * Width + toX] = colours[colour];
                if (++x < frame.Width) continue;
                x = 0;
                if (!frame.Interlaced)
                {
                    y++;
                }
                else
                {
                    // Every 8th line, every 8th from the 4th, every 4th from the 2nd, then the rest.
                    y += pass switch { 0 or 1 => 8, 2 => 4, _ => 2 };
                    while (y >= frame.Height && pass < 3) y = 4 >> pass++;
                }
                if (y >= frame.Height) return;
            }
        }
    }
}
