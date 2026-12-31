using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Linq;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Threading;
using Wpf.Ui.Controls;
using MenuItem = System.Windows.Controls.MenuItem;

namespace Velvet.Desktop;

/// <summary>The "Overlays" section of the main window: the list, its buttons and the editor for the selected one.
/// Also keeps the selection in step with the <see cref="OverlayCanvas"/> on the preview.</summary>
public partial class OverlayPanel : UserControl
{
    private const string DarkBox = "#1F1F1F";

    private static readonly (string Name, string Hex)[] Palette =
    {
        ("White", "#FFFFFF"), ("Black", "#000000"), ("Velvet red", "#7B2340"), ("Red", "#E5484D"), ("Orange", "#F28C28"),
        ("Yellow", "#FFD60A"), ("Green", "#2E9E5B"), ("Blue", "#2F6FED"), ("Purple", "#8250DF"),
    };

    // With the colour each one starts with.
    private static readonly (AnimatedStyle Style, string Name, string Hex)[] Styles =
    {
        (AnimatedStyle.Hellfire, "Hellfire", "#FF5A0F"), (AnimatedStyle.Magma, "Magma", "#FF4A0A"), (AnimatedStyle.NeonTube, "Neon tube", "#FF2FC0"),
        (AnimatedStyle.NeonWaves, "Neon waves", "#C02CFF"), (AnimatedStyle.Storm, "Storm", "#3C8CFF"), (AnimatedStyle.BlackSmoke, "Black smoke", "#C9CED6"),
        (AnimatedStyle.Cyber, "Cyber", "#FFD60A"), (AnimatedStyle.Galaxy, "Galaxy", "#A03CFF"), (AnimatedStyle.RedOps, "Red ops", "#FF1A24"),
        (AnimatedStyle.Toxic, "Toxic", "#2DFF4E"),
    };

    internal static string NameOf(AnimatedStyle style) => Styles.First(s => s.Style == style).Name;
    private static string ColorOf(AnimatedStyle style) => Styles.First(s => s.Style == style).Hex;

    private AppController _controller = null!;
    private OverlayCanvas _canvas = null!;
    private OverlayItem? _selected;
    private bool _loading = true;
    private int _importing;

    private List<OverlayItem> Items => _controller.Settings.Overlays;

    public OverlayPanel()
    {
        InitializeComponent();
        StyleCombo.ItemsSource = Styles.Select(s => s.Name).ToList();
        AddSwatches(ColorSwatches, "Text colour", hex => _selected!.Color = hex);
        AddSwatches(AccentSwatches, "Colour", hex => _selected!.Accent = hex);
    }

    internal void Attach(AppController controller, OverlayCanvas canvas)
    {
        _controller = controller;
        _canvas = canvas;
        canvas.Attach(controller);
        canvas.SelectionRequested += Select;
        canvas.ItemChanged += () =>
        {
            LoadValues();
            controller.ApplyOverlays();
        };
        canvas.DeleteRequested += DeleteSelected;
        ShowList();
    }

    /// <summary>Called a few times per second: a countdown goes on, and a clock gets wider and narrower.</summary>
    internal void Tick(bool streaming)
    {
        _canvas.Active = streaming;
        if (_selected?.Kind == OverlayKind.Timer) UpdateTimer();
        if (_selected?.Kind is OverlayKind.Timer or OverlayKind.Clock) _canvas.Refresh();
    }

    // ----- List --------------------------------------------------------------------------------

    /// <summary>Fills the list again after items were added, removed or moved.</summary>
    private void ShowList()
    {
        if (_selected != null && !Items.Contains(_selected)) _selected = null;
        _loading = true;
        var rows = Enumerable.Reverse(Items).Select(i => new OverlayRow(i)).ToList(); // the front-most on top
        ItemList.ItemsSource = rows;
        ItemList.SelectedItem = rows.Find(r => r.Item == _selected);
        _loading = false;
        ItemList.Visibility = rows.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
        EmptyText.Visibility = rows.Count > 0 ? Visibility.Collapsed : Visibility.Visible;
        ShowEditor();
    }

    private void Select(OverlayItem? item)
    {
        ItemList.SelectedItem = ItemList.Items.Cast<OverlayRow>().FirstOrDefault(r => r.Item == item);
    }

    private void OnItemSelected(object sender, SelectionChangedEventArgs e)
    {
        if (_loading) return;
        _selected = (ItemList.SelectedItem as OverlayRow)?.Item;
        ShowEditor();
    }

    private void OnListKeyDown(object sender, KeyEventArgs e)
    {
        // Enter and Space on an eye button come through here too, so only these two keys count.
        if (e.Key == Key.Delete && _selected != null) DeleteSelected();
        else if (e.Key == Key.Escape && _selected != null) Select(null);
        else return;
        e.Handled = true;
    }

    private void OnEyeClick(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.DataContext is not OverlayRow row) return;
        row.Item.Visible = !row.Item.Visible;
        Changed();
    }

    /// <summary>An item changed: draw it, save it, and show its new name and eye.</summary>
    private void Changed()
    {
        _controller.ApplyOverlays(); // first, so "Be right back" doesn't wait for anything
        foreach (OverlayRow row in ItemList.Items) row.Refresh();
        _canvas.Refresh();
        UpdateButtons();
    }

    /// <summary>The list itself changed.</summary>
    private void ListChanged()
    {
        _controller.ApplyOverlays();
        ShowList();
    }

    private bool CoverShown => Items.Any(i => i.Kind == OverlayKind.Cover && i.Visible);

    /// <summary>One place stays free for "Be right back", which must always work.</summary>
    private bool HasRoom => Items.Count < Settings.MaxOverlays - (Items.Any(i => i.Kind == OverlayKind.Cover) ? 0 : 1);

    private void UpdateButtons()
    {
        const string full = "That's as many overlays as Velvet can show. Delete one first.";
        AddButton.IsEnabled = HasRoom;
        AddButton.ToolTip = HasRoom ? "Add a picture, text, a clock and more. You can also drop pictures on the preview." : full;

        bool shown = CoverShown;
        CoverButton.Content = shown ? "I'm back" : "Be right back";
        CoverButton.Appearance = shown ? ControlAppearance.Caution : ControlAppearance.Secondary;
        if (shown) CoverButton.Foreground = Brushes.Black; // white is hard to read on orange
        else CoverButton.ClearValue(ForegroundProperty);
        CoverButton.Icon = new SymbolIcon { Symbol = shown ? SymbolRegular.Video24 : SymbolRegular.DrinkCoffee24 };
        CoverButton.ToolTip = shown ? "Your picture is covered. Click to show yourself again."
            : "Cover your whole picture with one click. Your microphone stays on.";
        AutomationProperties.SetName(CoverButton, shown ? "I'm back, show my picture" : "Be right back, cover my picture");

        int index = _selected == null ? -1 : Items.IndexOf(_selected);
        ForwardButton.IsEnabled = CanMove(index, index + 1);
        BackButton.IsEnabled = CanMove(index, index - 1);
        DuplicateButton.IsEnabled = HasRoom && _selected?.Kind != OverlayKind.Animated;
    }

    /// <summary>An animated frame stays behind everything else.</summary>
    private bool CanMove(int index, int target) => index >= 0 && target >= 0 && index < Items.Count && target < Items.Count
        && Items[index].Kind != OverlayKind.Animated && Items[target].Kind != OverlayKind.Animated;

    // ----- Adding, moving, deleting ------------------------------------------------------------------

    private void OnAddClick(object sender, RoutedEventArgs e)
    {
        var menu = new ContextMenu { PlacementTarget = AddButton, Placement = System.Windows.Controls.Primitives.PlacementMode.Bottom };
        Entry("Picture…", SymbolRegular.Image24, "A logo, a photo or a moving GIF", ChoosePictures);
        Entry("Text", SymbolRegular.TextT24, "Any text", () => Add(OverlayKind.Text));
        Entry("Name tag", SymbolRegular.PersonTag24, "Your name with a smaller line below", () => Add(OverlayKind.NameTag));
        Entry("Clock", SymbolRegular.Clock24, "The time of day", () => Add(OverlayKind.Clock));
        Entry("Countdown", SymbolRegular.Timer24, "Counts down up to 60 minutes", () => Add(OverlayKind.Timer));
        Entry("Frame", SymbolRegular.BorderOutside24, "A border around your picture", () => Add(OverlayKind.Frame));
        Entry("Animated frame", SymbolRegular.Fire24, "Fire, neon, lightning and more, moving around your picture", AddAnimated);
        Entry("Be right back", SymbolRegular.DrinkCoffee24, "Covers your whole picture straight away", () => Add(OverlayKind.Cover));
        menu.IsOpen = true;

        void Entry(string header, SymbolRegular symbol, string tooltip, Action action)
        {
            var item = new MenuItem { Header = header, ToolTip = tooltip, Icon = new SymbolIcon { Symbol = symbol, FontSize = 16 } };
            item.Click += (_, _) => action();
            menu.Items.Add(item);
        }
    }

    /// <summary>There is only one, so if it exists, it is shown and selected instead.</summary>
    private void AddAnimated()
    {
        if (Items.Find(i => i.Kind == OverlayKind.Animated) is not { } item)
        {
            Add(OverlayKind.Animated);
            return;
        }
        item.Visible = true;
        Select(item);
        Changed();
        Editor.BringIntoView();
    }

    private void Add(OverlayKind kind)
    {
        if (!HasRoom) return;
        OverlayItem item = Create(kind);
        if (!item.FillsPicture) Place(item);
        Insert(item);
        // Someone who adds text wants to type it.
        if (kind != OverlayKind.Animated && TextGroup.Visibility == Visibility.Visible)
        {
            Dispatcher.BeginInvoke(DispatcherPriority.Input, () =>
            {
                TextInput.Focus();
                TextInput.SelectAll();
            });
        }
    }

    internal static OverlayItem Create(OverlayKind kind) => kind switch
    {
        OverlayKind.Picture => new OverlayItem { Kind = kind, Size = 22 },
        OverlayKind.Text => new OverlayItem { Kind = kind, Size = 7, Text = "Your text", Box = true, Accent = DarkBox },
        OverlayKind.NameTag => new OverlayItem { Kind = kind, Size = 6, Text = "Your name", Detail = "What you do" },
        OverlayKind.Clock => new OverlayItem { Kind = kind, Size = 8, Box = true, Accent = DarkBox },
        OverlayKind.Timer => new OverlayItem { Kind = kind, Size = 10, Box = true, Accent = DarkBox },
        OverlayKind.Cover => new OverlayItem { Kind = kind, Text = "Be right back", Detail = "Just a moment" },
        OverlayKind.Animated => new OverlayItem { Kind = kind, Accent = ColorOf(AnimatedStyle.Hellfire) },
        _ => new OverlayItem { Kind = kind },
    };

    /// <summary>Puts a new item in a free corner, away from the face and the Velvet badge.</summary>
    private void Place(OverlayItem item)
    {
        double aspect = (double)_controller.Format.Width / _controller.Format.Height;
        Rect box = OverlayRenderer.Bounds(item, aspect);
        const double widest = 0.32; // a long logo would reach the face
        if (item.Kind == OverlayKind.Picture && box.Width > widest)
        {
            item.Size = Math.Max(2, item.Size * widest / box.Width);
            box = OverlayRenderer.Bounds(item, aspect);
        }
        if (box.IsEmpty) return;
        var whole = new Rect(0, 0, 1, 1);
        var taken = Items.Where(i => i.Visible && !i.FillsPicture)
            .Select(i => OverlayGeometry.Place(OverlayRenderer.Bounds(i, aspect), new Point(i.X, i.Y), i.Rotation, whole).Extent).ToList();
        Corner[] order = item.Kind is OverlayKind.NameTag or OverlayKind.Text
            ? new[] { Corner.BottomLeft, Corner.TopLeft, Corner.TopRight }
            : new[] { Corner.TopRight, Corner.TopLeft, Corner.BottomLeft };
        Point spot = OverlayGeometry.FreeSpot(box.Size, aspect, taken, order);
        item.X = Math.Clamp(spot.X, 0, 1);
        item.Y = Math.Clamp(spot.Y, 0, 1);
    }

    /// <summary>Adds an item in front, but behind a hidden "Be right back": that should cover it when it's shown.
    /// A countdown goes in front of it, because the two are useful together.</summary>
    private void Insert(OverlayItem item)
    {
        int index = item.Kind == OverlayKind.Animated ? 0 : Items.Count;
        if (item.Kind is not (OverlayKind.Cover or OverlayKind.Timer) && !CoverShown)
        {
            while (index > 0 && Items[index - 1].Kind == OverlayKind.Cover) index--;
        }
        Items.Insert(index, item);
        _selected = item;
        ListChanged();
        Dispatcher.BeginInvoke(DispatcherPriority.Loaded, () => Editor.BringIntoView());
    }

    private void ChoosePictures()
    {
        if (PickPictures("Add pictures", true) is { } files) AddPictures(files, null);
    }

    private string[]? PickPictures(string title, bool several)
    {
        var dialog = new Microsoft.Win32.OpenFileDialog
        {
            Title = title,
            Filter = "Pictures|*.png;*.jpg;*.jpeg;*.gif;*.bmp;*.webp;*.heic;*.tif;*.tiff|All files (*.*)|*.*",
            Multiselect = several,
        };
        return dialog.ShowDialog(Window.GetWindow(this)) == true ? dialog.FileNames : null;
    }

    /// <summary>Adds pictures as overlays, the first one at a spot in the picture (0..1) if there is one.</summary>
    internal async void AddPictures(IEnumerable<string> files, Point? spot)
    {
        string? problem = null;
        foreach (string file in files)
        {
            if (!HasRoom)
            {
                problem = $"Velvet can show up to {Settings.MaxOverlays} overlays. Delete one first.";
                break;
            }
            (string? name, string? error) = await Import(file);
            if (name == null)
            {
                problem = $"{System.IO.Path.GetFileName(file)}: {error}";
                continue;
            }
            if (!HasRoom) continue; // others were added meanwhile
            OverlayItem item = Create(OverlayKind.Picture);
            item.File = name;
            Place(item);
            if (spot is { } p) (item.X, item.Y) = (Math.Clamp(p.X, 0, 1), Math.Clamp(p.Y, 0, 1));
            spot = null;
            Insert(item);
        }
        ShowPictureError(problem);
    }

    /// <summary>Reads and copies the picture on another thread, so "Be right back" always answers at once.</summary>
    private async Task<(string? Name, string? Error)> Import(string file)
    {
        _importing++;
        try
        {
            return await Task.Run(() => (OverlayPictures.Import(file, out string? error), error));
        }
        catch (Exception ex)
        {
            return (null, ex.Message);
        }
        finally
        {
            _importing--;
        }
    }

    /// <summary>Not while a new picture is on its way, because no item uses that one yet.</summary>
    private void DeleteUnusedPictures()
    {
        if (_importing == 0) OverlayPictures.DeleteUnused(Items);
    }

    private void ShowPictureError(string? problem)
    {
        PictureError.Message = problem ?? "";
        PictureError.IsOpen = problem != null;
        if (problem != null) PictureError.BringIntoView();
    }

    private async void OnReplaceClick(object sender, RoutedEventArgs e)
    {
        OverlayItem? item = _selected;
        if (item == null || PickPictures("Choose another picture", false) is not { Length: > 0 } files) return;
        (string? name, string? error) = await Import(files[0]);
        ShowPictureError(name == null ? $"{System.IO.Path.GetFileName(files[0])}: {error}" : null);
        if (name == null) return;
        item.File = name;
        Changed();
        DeleteUnusedPictures();
    }

    /// <summary>One click covers the picture, the next one shows it again.</summary>
    private void OnCoverClick(object sender, RoutedEventArgs e)
    {
        if (CoverShown)
        {
            foreach (OverlayItem shown in Items.Where(i => i.Kind == OverlayKind.Cover)) shown.Visible = false;
            Changed();
            return;
        }
        OverlayItem? cover = _selected?.Kind == OverlayKind.Cover ? _selected : Items.LastOrDefault(i => i.Kind == OverlayKind.Cover);
        if (cover != null)
        {
            cover.Visible = true;
            Changed();
            return;
        }
        Items.Add(Create(OverlayKind.Cover));
        ListChanged();
    }

    private void OnForwardClick(object sender, RoutedEventArgs e) => MoveSelected(1);

    private void OnBackClick(object sender, RoutedEventArgs e) => MoveSelected(-1);

    private void MoveSelected(int by)
    {
        int index = _selected == null ? -1 : Items.IndexOf(_selected), target = index + by;
        if (!CanMove(index, target)) return;
        (Items[index], Items[target]) = (Items[target], Items[index]);
        ListChanged();
    }

    private void OnDuplicateClick(object sender, RoutedEventArgs e)
    {
        if (_selected is null or { Kind: OverlayKind.Animated } || !HasRoom) return;
        OverlayItem copy = _selected.Clone();
        copy.Id = Guid.NewGuid().ToString("N");
        // A little to the side, towards the middle, so both can be seen.
        copy.X += copy.X > 0.5 ? -0.03 : 0.03;
        copy.Y += copy.Y > 0.5 ? -0.05 : 0.05;
        Items.Insert(Items.IndexOf(_selected) + 1, copy);
        _selected = copy;
        ListChanged();
    }

    private void OnDeleteClick(object sender, RoutedEventArgs e) => DeleteSelected();

    private void DeleteSelected()
    {
        if (_selected == null) return;
        bool keyboardInList = ItemList.IsKeyboardFocusWithin;
        int index = Items.IndexOf(_selected);
        Items.Remove(_selected);
        // From the list, go on to the next one, so several can be deleted with the keyboard.
        _selected = keyboardInList && Items.Count > 0 ? Items[Math.Clamp(index - 1, 0, Items.Count - 1)] : null;
        ListChanged();
        DeleteUnusedPictures(); // a duplicate still uses its picture
        if (!keyboardInList) return;
        if (_selected == null) AddButton.Focus();
        else Dispatcher.BeginInvoke(DispatcherPriority.Input, () => (ItemList.ItemContainerGenerator.ContainerFromItem(ItemList.SelectedItem) as UIElement)?.Focus());
    }

    // ----- Editor ----------------------------------------------------------------------------------

    /// <summary>Shows the controls that fit the selected item.</summary>
    private void ShowEditor()
    {
        _canvas.Selected = _selected;
        UpdateButtons();
        Editor.Visibility = Show(_selected != null);
        if (_selected is not { } item) return;

        OverlayKind kind = item.Kind;
        bool boxed = kind is OverlayKind.Text or OverlayKind.Clock or OverlayKind.Timer;
        ReplaceButton.Visibility = Show(kind == OverlayKind.Picture);
        StyleGroup.Visibility = MotionGroup.Visibility = Show(kind == OverlayKind.Animated);
        TextGroup.Visibility = Show(kind is OverlayKind.Text or OverlayKind.NameTag or OverlayKind.Cover or OverlayKind.Animated);
        DetailGroup.Visibility = Show(kind is OverlayKind.NameTag or OverlayKind.Cover);
        TimerGroup.Visibility = Show(kind == OverlayKind.Timer);
        ColorGroup.Visibility = Show(kind is not (OverlayKind.Picture or OverlayKind.Frame));
        BoxGroup.Visibility = Show(boxed);
        AccentGroup.Visibility = Show(kind != OverlayKind.Picture && (!boxed || item.Box));
        PlaceGroup.Visibility = PlaceHint.Visibility = Show(!item.FillsPicture);
        OpacityGroup.Visibility = Show(kind is not (OverlayKind.Cover or OverlayKind.Animated)); // a cover is there to hide the picture

        TextLabel.Text = kind is OverlayKind.NameTag or OverlayKind.Animated ? "Name" : "Text";
        TextInput.PlaceholderText = kind == OverlayKind.Animated ? "Optional" : "";
        AutomationProperties.SetName(TextInput, TextLabel.Text);
        TextInput.AcceptsReturn = kind == OverlayKind.Text;
        TextInput.TextWrapping = kind == OverlayKind.Text ? TextWrapping.Wrap : TextWrapping.NoWrap;
        TextInput.MaxHeight = kind == OverlayKind.Text ? 110 : double.PositiveInfinity;
        AccentLabel.Text = kind switch
        {
            OverlayKind.NameTag => "Bar colour",
            OverlayKind.Frame => "Frame colour",
            OverlayKind.Animated => "Frame colour",
            OverlayKind.Cover => "Background colour",
            _ => "Box colour",
        };
        AutomationProperties.SetName(AccentInput, AccentLabel.Text + " code");
        foreach (FrameworkElement swatch in AccentSwatches.Children)
        {
            AutomationProperties.SetName(swatch, $"{AccentLabel.Text}: {swatch.ToolTip}");
        }

        _loading = true;
        TextInput.Text = item.Text;
        DetailInput.Text = item.Detail;
        ColorInput.Text = item.Color;
        AccentInput.Text = item.Accent;
        BoxSwitch.IsChecked = item.Box;
        StyleCombo.SelectedItem = NameOf(item.Style);
        _loading = false;
        LoadValues();

        static Visibility Show(bool show) => show ? Visibility.Visible : Visibility.Collapsed;
    }

    /// <summary>Shows everything that can change outside of its own control.</summary>
    private void LoadValues()
    {
        if (_selected is not { } item) return;
        _loading = true;
        MinutesSlider.Value = item.Minutes;
        SizeSlider.Value = item.Size;
        RotationSlider.Value = item.Rotation;
        OpacitySlider.Value = item.Opacity;
        GlowSlider.Value = item.Glow;
        SpeedSlider.Value = item.Speed;
        BorderSlider.Value = item.Border;
        _loading = false;
        UpdateLabels();
    }

    private void UpdateLabels()
    {
        if (_selected is not { } item) return;
        MinutesValue.Text = $"{item.Minutes} min";
        SizeValue.Text = $"{item.Size:0} %";
        RotationValue.Text = $"{item.Rotation:0}°";
        OpacityValue.Text = $"{item.Opacity} %";
        GlowValue.Text = $"{item.Glow} %";
        SpeedValue.Text = $"{item.Speed} %";
        BorderValue.Text = $"{item.Border} %";
        MarkSwatch(ColorSwatches, item.Color);
        MarkSwatch(AccentSwatches, item.Accent);
        if (item.Kind == OverlayKind.Timer) UpdateTimer();
    }

    private void OnTextChanged(object sender, TextChangedEventArgs e)
    {
        if (_loading || _selected == null) return;
        _selected.Text = TextInput.Text.Replace("\r\n", "\n");
        _selected.Detail = DetailInput.Text;
        Changed();
    }

    private void OnSliderChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (_loading || _selected == null) return;
        // Only the one that moved: the others would round what was set with the mouse.
        if (sender == MinutesSlider) _selected.Minutes = (int)Math.Round(MinutesSlider.Value);
        else if (sender == SizeSlider) _selected.Size = Math.Round(SizeSlider.Value, 1);
        else if (sender == OpacitySlider) _selected.Opacity = (int)Math.Round(OpacitySlider.Value);
        else if (sender == GlowSlider) _selected.Glow = (int)Math.Round(GlowSlider.Value);
        else if (sender == SpeedSlider) _selected.Speed = (int)Math.Round(SpeedSlider.Value);
        else if (sender == BorderSlider) _selected.Border = (int)Math.Round(BorderSlider.Value);
        else if (sender == RotationSlider)
        {
            double angle = Math.Round(RotationSlider.Value);
            // Straight is hard to hit with the mouse; the arrow keys still reach every degree.
            _selected.Rotation = RotationSlider.IsMouseCaptureWithin && Math.Abs(angle) < 5 ? 0 : angle;
        }
        UpdateLabels();
        Changed();
    }

    /// <summary>Every style has a colour that suits it. One the user chose stays.</summary>
    private void OnStyleSelected(object sender, SelectionChangedEventArgs e)
    {
        if (_loading || _selected == null || StyleCombo.SelectedIndex < 0) return;
        bool ownColor = !string.Equals(_selected.Accent, ColorOf(_selected.Style), StringComparison.OrdinalIgnoreCase);
        _selected.Style = Styles[StyleCombo.SelectedIndex].Style;
        if (!ownColor)
        {
            _selected.Accent = ColorOf(_selected.Style);
            _loading = true;
            AccentInput.Text = _selected.Accent;
            _loading = false;
        }
        UpdateLabels();
        Changed();
    }

    private void OnBoxChanged(object sender, RoutedEventArgs e)
    {
        if (_loading || _selected == null) return;
        _selected.Box = BoxSwitch.IsChecked == true;
        AccentGroup.Visibility = _selected.Box ? Visibility.Visible : Visibility.Collapsed;
        Changed();
    }

    // ----- Colours ---------------------------------------------------------------------------------

    private void AddSwatches(Panel panel, string label, Action<string> use)
    {
        foreach ((string name, string hex) in Palette)
        {
            var dot = new Border
            {
                Width = 18,
                Height = 18,
                CornerRadius = new CornerRadius(9),
                BorderThickness = new Thickness(1),
                Background = new SolidColorBrush((Color)ColorConverter.ConvertFromString(hex)),
            };
            dot.SetResourceReference(Border.BorderBrushProperty, "TextFillColorSecondaryBrush"); // white on white, black on black
            var swatch = new Wpf.Ui.Controls.Button
            {
                Content = dot,
                Tag = hex,
                ToolTip = name,
                Padding = new Thickness(2),
                BorderThickness = new Thickness(2),
                Appearance = ControlAppearance.Transparent,
                HorizontalAlignment = HorizontalAlignment.Center,
            };
            AutomationProperties.SetName(swatch, $"{label}: {name}");
            swatch.Click += (_, _) =>
            {
                if (_selected == null) return;
                use(hex);
                _loading = true;
                ColorInput.Text = _selected.Color;
                AccentInput.Text = _selected.Accent;
                _loading = false;
                UpdateLabels();
                Changed();
            };
            panel.Children.Add(swatch);
        }
    }

    /// <summary>A ring around the colour in use.</summary>
    private static void MarkSwatch(Panel panel, string color)
    {
        foreach (Wpf.Ui.Controls.Button swatch in panel.Children)
        {
            bool current = string.Equals((string)swatch.Tag, color, StringComparison.OrdinalIgnoreCase);
            if (current) swatch.SetResourceReference(BorderBrushProperty, "AccentFillColorDefaultBrush");
            else swatch.BorderBrush = Brushes.Transparent;
            AutomationProperties.SetItemStatus(swatch, current ? "Selected" : "");
        }
    }

    private void OnHexChanged(object sender, TextChangedEventArgs e)
    {
        if (_loading || _selected == null) return;
        var box = (System.Windows.Controls.TextBox)sender;
        // "#abc" is a colour too, but also the beginning of a longer one; it counts when the box is left.
        if (box.Text.Trim().TrimStart('#').Length == 6) UseHex(box);
    }

    private void OnHexLostFocus(object sender, KeyboardFocusChangedEventArgs e)
    {
        if (_selected == null) return;
        var box = (System.Windows.Controls.TextBox)sender;
        UseHex(box);
        _loading = true;
        box.Text = box == ColorInput ? _selected.Color : _selected.Accent; // tidy up, or back to the last good one
        _loading = false;
    }

    private void UseHex(System.Windows.Controls.TextBox box)
    {
        if (Settings.ParseColor(box.Text) is not { } color || color == (box == ColorInput ? _selected!.Color : _selected!.Accent)) return;
        if (box == ColorInput) _selected.Color = color;
        else _selected.Accent = color;
        UpdateLabels();
        Changed();
    }

    // ----- Countdown ---------------------------------------------------------------------------------

    private void OnTimerClick(object sender, RoutedEventArgs e)
    {
        if (_selected is not { Kind: OverlayKind.Timer } item) return;
        item.EndsAtUtc = item.EndsAtUtc == null ? DateTime.UtcNow.AddMinutes(item.Minutes) : null;
        UpdateTimer();
        Changed();
    }

    private void UpdateTimer()
    {
        if (_selected is not { } item) return;
        TimeSpan? left = item.EndsAtUtc - DateTime.UtcNow;
        (string label, SymbolRegular symbol, string status) = left switch
        {
            null => ("Start", SymbolRegular.Play24, "Ready"),
            { Ticks: > 0 } t => ("Stop", SymbolRegular.Stop24, "Running"),
            _ => ("Reset", SymbolRegular.ArrowReset24, "Time's up"),
        };
        MinutesSlider.IsEnabled = left == null;
        TimerStatus.Text = status;
        if (Equals(TimerButton.Content, label)) return;
        TimerButton.Content = label;
        TimerButton.Icon = new SymbolIcon { Symbol = symbol };
        TimerButton.ToolTip = label switch
        {
            "Start" => "Start counting down",
            "Stop" => "Stop and go back to the full time",
            _ => "Go back to the full time",
        };
        AutomationProperties.SetName(TimerButton, label + " countdown");
    }
}

/// <summary>A line in the list of overlays.</summary>
internal sealed class OverlayRow : INotifyPropertyChanged
{
    public OverlayRow(OverlayItem item) => Item = item;

    public event PropertyChangedEventHandler? PropertyChanged;

    public OverlayItem Item { get; }

    public void Refresh() => PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(null));

    private string KindName => Item.Kind switch
    {
        OverlayKind.NameTag => "Name tag",
        OverlayKind.Timer => "Countdown",
        OverlayKind.Cover => "Be right back",
        OverlayKind.Animated => "Animated frame",
        _ => Item.Kind.ToString(),
    };

    public string Name
    {
        get
        {
            string own = Item.Kind switch
            {
                OverlayKind.Picture => System.IO.Path.GetFileNameWithoutExtension(Item.File),
                OverlayKind.Animated => OverlayPanel.NameOf(Item.Style),
                _ => Item.Text,
            };
            own = string.Join(" ", own.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries));
            return own.Length > 0 ? own : KindName;
        }
    }

    public SymbolRegular Symbol => Item.Kind switch
    {
        OverlayKind.Picture => SymbolRegular.Image24,
        OverlayKind.Text => SymbolRegular.TextT24,
        OverlayKind.NameTag => SymbolRegular.PersonTag24,
        OverlayKind.Clock => SymbolRegular.Clock24,
        OverlayKind.Timer => SymbolRegular.Timer24,
        OverlayKind.Frame => SymbolRegular.BorderOutside24,
        OverlayKind.Animated => SymbolRegular.Fire24,
        _ => SymbolRegular.DrinkCoffee24,
    };

    public SymbolRegular EyeSymbol => Item.Visible ? SymbolRegular.Eye24 : SymbolRegular.EyeOff24;
    public string EyeLabel => $"{(Item.Visible ? "Hide" : "Show")} {Name}";
    public double Strength => Item.Visible ? 1 : 0.5;

    /// <summary>What screen readers announce in the list.</summary>
    public override string ToString() => (Name == KindName ? Name : $"{KindName}: {Name}") + (Item.Visible ? "" : ", hidden");
}
