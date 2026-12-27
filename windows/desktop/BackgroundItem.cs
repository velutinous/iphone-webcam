using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;

namespace Velvet.Desktop;

/// <summary>What to show behind the user: the room, the room blurred, a built-in scene or an own picture.</summary>
internal sealed record BackgroundItem(string Id, string Name)
{
    private const string BuiltInPrefix = "builtin:";
    private const string FilePrefix = "file:";
    private static readonly string[] Extensions = { ".jpg", ".jpeg", ".png", ".bmp", ".webp", ".heic", ".tif", ".tiff" };

    public static readonly BackgroundItem Room = new("", "My room");
    public static readonly BackgroundItem Blur = new("blur", "Blur");

    /// <summary>Used when a picture is gone, because showing the room instead could be a nasty surprise.</summary>
    public const string Fallback = BuiltInPrefix + "1";

    public bool IsFile => Id.StartsWith(FilePrefix, StringComparison.Ordinal);

    /// <summary>What screen readers announce in the list.</summary>
    public override string ToString() => Name;

    public static bool IsPicture(string path) => Extensions.Contains(Path.GetExtension(path), StringComparer.OrdinalIgnoreCase);

    /// <summary>The room, blur, the built-in scenes, then the added pictures.</summary>
    public static List<BackgroundItem> All()
    {
        var items = new List<BackgroundItem> { Room, Blur };
        for (int id = 1; Engine.GetBackgroundName(id) is { } name; id++) items.Add(new BackgroundItem(BuiltInPrefix + id, name));
        try
        {
            if (Directory.Exists(Settings.BackgroundsFolder))
            {
                items.AddRange(Directory.EnumerateFiles(Settings.BackgroundsFolder).Where(IsPicture)
                    .Select(FromFile).OrderBy(b => b.Name, StringComparer.CurrentCultureIgnoreCase));
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            // Offer the built-in ones.
        }
        return items;
    }

    /// <summary>Switches the engine to a scene or picture ("" = none).</summary>
    public static void Use(string id)
    {
        if (id.Length == 0)
        {
            Engine.SetBackground(0);
            return;
        }
        if (id.StartsWith(BuiltInPrefix, StringComparison.Ordinal) && int.TryParse(id[BuiltInPrefix.Length..], out int number) &&
            number > 0 && Engine.SetBackground(number)) return;
        if (id.StartsWith(FilePrefix, StringComparison.Ordinal) && Engine.SetBackgroundFile(PathOf(id)) == null) return;
        Engine.SetBackground(1); // see Fallback
    }

    /// <summary>Copies a picture into Velvet's folder, so it keeps working if the original is moved.
    /// Returns the new item, or null and what's wrong with the file.</summary>
    public static BackgroundItem? Import(string path, out string? error)
    {
        error = IsPicture(path) ? Engine.CheckBackgroundFile(path) : "Please use a JPEG or PNG picture.";
        if (error != null) return null;
        try
        {
            Directory.CreateDirectory(Settings.BackgroundsFolder);
            string name = Path.GetFileNameWithoutExtension(path), extension = Path.GetExtension(path);
            string target = Path.Combine(Settings.BackgroundsFolder, name + extension);
            // A different picture with the same name gets a number; the same picture is reused.
            for (int n = 2; File.Exists(target) && !FilterItem.SameContent(path, target); n++)
            {
                target = Path.Combine(Settings.BackgroundsFolder, $"{name} ({n}){extension}");
            }
            if (!File.Exists(target)) File.Copy(path, target);
            return FromFile(target);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            error = "The picture couldn't be copied: " + ex.Message;
            return null;
        }
    }

    /// <summary>Removes Velvet's copy of an added picture.</summary>
    public void Delete()
    {
        if (!IsFile) return;
        try
        {
            File.Delete(PathOf(Id));
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            // Still in use or protected: it stays in the list.
        }
    }

    private static BackgroundItem FromFile(string path) => new(FilePrefix + Path.GetFileName(path), Path.GetFileNameWithoutExtension(path));

    // Only the file name counts, so a settings file can't point outside the folder.
    private static string PathOf(string id) => Path.Combine(Settings.BackgroundsFolder, Path.GetFileName(id[FilePrefix.Length..]));
}
