using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;

namespace Velvet.Desktop;

/// <summary>A colour filter the user can pick: none, one built into the engine, or an imported .cube file.</summary>
internal sealed record FilterItem(string Id, string Name)
{
    private const string BuiltInPrefix = "builtin:";
    private const string FilePrefix = "file:";

    public static readonly FilterItem None = new("", "None");

    public bool IsFile => Id.StartsWith(FilePrefix, StringComparison.Ordinal);

    /// <summary>What screen readers announce in the list.</summary>
    public override string ToString() => Name;

    /// <summary>None, the built-in filters, then the imported files.</summary>
    public static List<FilterItem> All()
    {
        var items = new List<FilterItem> { None };
        for (int id = 1; Engine.GetFilterName(id) is { } name; id++) items.Add(new FilterItem(BuiltInPrefix + id, name));
        try
        {
            if (Directory.Exists(Settings.FiltersFolder))
            {
                items.AddRange(Directory.EnumerateFiles(Settings.FiltersFolder, "*.cube")
                    .Select(FromFile).OrderBy(f => f.Name, StringComparer.CurrentCultureIgnoreCase));
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            // Offer the built-in ones.
        }
        return items;
    }

    /// <summary>Switches the engine to a filter. A file that's gone or damaged counts as no filter.</summary>
    public static void Use(string id)
    {
        if (id.StartsWith(BuiltInPrefix, StringComparison.Ordinal) && int.TryParse(id[BuiltInPrefix.Length..], out int number) &&
            Engine.SetFilter(number)) return;
        if (id.StartsWith(FilePrefix, StringComparison.Ordinal) && Engine.SetFilterFile(PathOf(id)) == null) return;
        Engine.SetFilter(0);
    }

    /// <summary>Copies a .cube file into Velvet's folder, so it keeps working if the original is moved.
    /// Returns the new filter, or null and what's wrong with the file.</summary>
    public static FilterItem? Import(string path, out string? error)
    {
        error = Engine.CheckFilterFile(path);
        if (error != null) return null;
        try
        {
            Directory.CreateDirectory(Settings.FiltersFolder);
            string name = Path.GetFileNameWithoutExtension(path);
            string target = Path.Combine(Settings.FiltersFolder, name + ".cube");
            // A different file with the same name gets a number; the same file is reused.
            for (int n = 2; File.Exists(target) && !SameContent(path, target); n++)
            {
                target = Path.Combine(Settings.FiltersFolder, $"{name} ({n}).cube");
            }
            if (!File.Exists(target)) File.Copy(path, target);
            return FromFile(target);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            error = "The file couldn't be copied: " + ex.Message;
            return null;
        }
    }

    /// <summary>Removes Velvet's copy of an imported file.</summary>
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

    private static FilterItem FromFile(string path) => new(FilePrefix + Path.GetFileName(path), Path.GetFileNameWithoutExtension(path));

    // Only the file name counts, so a settings file can't point outside the folder.
    private static string PathOf(string id) => Path.Combine(Settings.FiltersFolder, Path.GetFileName(id[FilePrefix.Length..]));

    internal static bool SameContent(string a, string b) =>
        new FileInfo(a).Length == new FileInfo(b).Length && File.ReadAllBytes(a).AsSpan().SequenceEqual(File.ReadAllBytes(b));
}
