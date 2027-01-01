using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Linq;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using Wpf.Ui.Controls;
using MenuItem = System.Windows.Controls.MenuItem;
using TextBlock = System.Windows.Controls.TextBlock;

namespace Velvet.Desktop;

public partial class MainWindow : FluentWindow
{
    private readonly AppController _controller;
    private readonly WriteableBitmap _preview;
    private readonly Dictionary<string, TextBlock> _statusValues = new();
    private long _lastPreviewId;
    private bool _renderingHooked;
    private bool _allowClose;
    private bool _initializing = true;
    private bool _updatingDevices;
    private ConnectionState _lastState = (ConnectionState)(-1);

    internal event Action? HiddenToTray;
    internal event Action? ExitRequested;
    internal event Action<string>? SettingsRequested;

    private Settings Settings => _controller.Settings;

    internal MainWindow(AppController controller)
    {
        InitializeComponent();
        PickOnly.Apply(DeviceCombo);
        _controller = controller;
        ThemeService.Register(this);

        VersionText.Text = AppController.Version + (controller.DevMode ? "  (dev)" : "");
        _preview = new WriteableBitmap(Engine.PreviewWidth, Engine.PreviewHeight, 96, 96, PixelFormats.Bgra32, null);
        PreviewImage.Source = _preview;

        AddStatusTile("phone", SymbolRegular.Phone24, "Device");
        AddStatusTile("resolution", SymbolRegular.SlideSize24, "Resolution");
        AddStatusTile("fps", SymbolRegular.TopSpeed24, "Frame rate");
        AddStatusTile("bitrate", SymbolRegular.DataUsage24, "Bitrate");
        AddStatusTile("decoder", SymbolRegular.BrainCircuit24, "Decoder");
        AddStatusTile("camera", SymbolRegular.Video24, "Virtual camera");
        AddStatusTile("faces", SymbolRegular.Person24, "Faces");

        OverlaysPanel.Attach(controller, OverlaysCanvas);
        LoadLookControls();
        ShowLooks(null);
        MirrorToggle.IsChecked = Settings.Mirror;
        RotateToggle.IsChecked = Settings.Rotate180;
        BadgeSwitch.IsChecked = Settings.ShowBadge;
        ShowBadgeNote();
        StatusPanel.Visibility = Settings.ShowStatusPanel ? Visibility.Visible : Visibility.Collapsed;
        UpdateEffectControls();

        CameraInfoBar.IsOpen = controller.CameraError != null;
        CameraInfoBar.Message = controller.DevMode
            ? "Development instance (--dev): the virtual camera isn't registered."
            : "Other apps can't see Velvet yet. Reinstall Velvet (Windows 11 is required). " +
              $"Details: {controller.CameraError}";

        IsVisibleChanged += (_, _) => UpdatePreviewHook();
        StateChanged += (_, _) => UpdatePreviewHook();
        controller.Updated += Refresh;
        _initializing = false;
        Refresh();
    }

    internal void CloseForExit()
    {
        _allowClose = true;
        _controller.Updated -= Refresh;
        UnhookPreview();
        Close();
    }

    protected override void OnClosing(CancelEventArgs e)
    {
        if (!_allowClose)
        {
            e.Cancel = true;
            if (Settings.CloseToTray)
            {
                // Keep the virtual camera running in the tray.
                Hide();
                HiddenToTray?.Invoke();
            }
            else
            {
                // Exit the app; deferred because a window can't be closed from inside OnClosing.
                Dispatcher.BeginInvoke(() => ExitRequested?.Invoke());
            }
        }
        base.OnClosing(e);
    }

    // ----- Preview -----------------------------------------------------------------------------

    private void UpdatePreviewHook()
    {
        bool shouldRender = IsVisible && WindowState != WindowState.Minimized;
        if (shouldRender && !_renderingHooked)
        {
            CompositionTarget.Rendering += OnRendering;
            _renderingHooked = true;
            Engine.SetPreviewEnabled(true);
        }
        else if (!shouldRender)
        {
            UnhookPreview();
        }
    }

    private void UnhookPreview()
    {
        if (!_renderingHooked) return;
        CompositionTarget.Rendering -= OnRendering;
        _renderingHooked = false;
        Engine.SetPreviewEnabled(false);
    }

    private void OnRendering(object? sender, EventArgs e)
    {
        _preview.Lock();
        try
        {
            long id = Engine.GetPreviewFrame(_preview.BackBuffer, _preview.BackBufferStride, _lastPreviewId);
            if (id != 0)
            {
                _lastPreviewId = id;
                _preview.AddDirtyRect(new Int32Rect(0, 0, Engine.PreviewWidth, Engine.PreviewHeight));
            }
        }
        finally
        {
            _preview.Unlock();
        }
    }

    private void ClearPreview()
    {
        var black = new byte[Engine.PreviewWidth * Engine.PreviewHeight * 4];
        _preview.WritePixels(new Int32Rect(0, 0, Engine.PreviewWidth, Engine.PreviewHeight), black, Engine.PreviewWidth * 4, 0);
    }

    private void OnPreviewSizeChanged(object sender, SizeChangedEventArgs e) =>
        PreviewHost.Clip = new RectangleGeometry(new Rect(e.NewSize), 8, 8);

    // ----- Status --------------------------------------------------------------------------------

    private void AddStatusTile(string key, SymbolRegular symbol, string label)
    {
        var grid = new Grid();
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        grid.ColumnDefinitions.Add(new ColumnDefinition());
        var icon = new SymbolIcon { Symbol = symbol, FontSize = 20, VerticalAlignment = VerticalAlignment.Center };
        var text = new StackPanel { Margin = new Thickness(12, 0, 0, 0) };
        var caption = new TextBlock { Text = label, FontSize = 12 };
        caption.SetResourceReference(TextBlock.ForegroundProperty, "TextFillColorSecondaryBrush");
        var value = new TextBlock { Text = "—", TextTrimming = TextTrimming.CharacterEllipsis, Margin = new Thickness(0, 2, 0, 0) };
        text.Children.Add(caption);
        text.Children.Add(value);
        Grid.SetColumn(text, 1);
        grid.Children.Add(icon);
        grid.Children.Add(text);
        var tile = new Border { Child = grid, Padding = new Thickness(12, 10, 12, 10), Margin = new Thickness(0, 0, 0, 6) };
        tile.SetResourceReference(StyleProperty, "Surface");
        StatusTiles.Children.Add(tile);
        _statusValues[key] = value;
    }

    private void SetStatus(string key, string value, Brush? brush = null)
    {
        TextBlock text = _statusValues[key];
        text.Text = value;
        text.ToolTip = value;
        if (brush != null) text.Foreground = brush;
        else text.ClearValue(TextBlock.ForegroundProperty);
    }

    private Brush ResourceBrush(string key) => (Brush)FindResource(key);

    private void Refresh()
    {
        EngineStatus s = _controller.Status;
        bool streaming = s.State == ConnectionState.Streaming && s.Width > 0;
        bool webcam = s.Source == SourceKind.Webcam;

        // Device card
        (string state, string dotKey) = s.State switch
        {
            ConnectionState.Streaming => ("Streaming", "SystemFillColorSuccessBrush"),
            ConnectionState.Connecting => ("Connecting…", "SystemFillColorCautionBrush"),
            ConnectionState.Reconnecting => ("Reconnecting…", "SystemFillColorCautionBrush"),
            _ => ("Not connected", "TextFillColorSecondaryBrush"),
        };
        string phone = !string.IsNullOrEmpty(s.DeviceName) ? s.DeviceName : s.Address;
        DeviceTitle.Text = string.IsNullOrEmpty(phone) ? "No camera" : phone;
        DeviceIcon.Symbol = webcam ? SymbolRegular.Camera24 : SymbolRegular.Phone24;
        PicturePanel.Visibility = webcam ? Visibility.Collapsed : Visibility.Visible;
        StateText.Text = state;
        StateDot.Fill = ResourceBrush(dotKey);
        // Details ("Can't reach ...") go into a tooltip and the preview overlay, so the panel layout never shifts.
        DeviceCard.ToolTip = s.State is ConnectionState.Connecting or ConnectionState.Reconnecting ? s.Message : null;

        bool active = s.State != ConnectionState.Idle;
        ConnectToggleButton.Icon = new SymbolIcon { Symbol = active ? SymbolRegular.PlugDisconnected24 : SymbolRegular.PlugConnected24 };
        ConnectToggleButton.ToolTip = active ? "Disconnect" : "Connect";
        System.Windows.Automation.AutomationProperties.SetName(ConnectToggleButton, active ? "Disconnect" : "Connect");
        ConnectToggleButton.IsEnabled = active || DeviceCombo.SelectedItem != null || Settings.HasLastDevice;

        UpdateDevices(s);

        // Title bar badges
        (string camera, string cameraKey) = s.Camera switch
        {
            CameraState.InUse => ("Camera in use", "SystemFillColorSuccessBrush"),
            CameraState.Ready => ("Camera ready", "SystemFillColorAttentionBrush"),
            _ => ("Camera unavailable", "SystemFillColorCriticalBrush"),
        };
        CameraPillText.Text = camera;
        CameraDot.Fill = TryBrush(cameraKey) ?? ResourceBrush("AccentFillColorDefaultBrush");
        UpdateFormatButton(s, streaming);

        // Status panel
        SetStatus("phone", string.IsNullOrEmpty(phone) ? "—" : webcam ? phone : string.IsNullOrEmpty(s.DeviceName) ? s.Address : $"{s.DeviceName} ({(s.Address == DeviceItem.Cable.Address ? "USB" : s.Address)})");
        SetStatus("resolution", streaming ? $"{s.Width} × {s.Height}" : "—");
        SetStatus("fps", streaming ? $"{s.Fps} fps" : "—");
        SetStatus("bitrate", streaming && !webcam ? $"{s.BitrateKbps / 1000.0:0.0} Mbit/s" : "—");
        SetStatus("decoder", streaming && !string.IsNullOrEmpty(s.Decoder)
            ? (s.HardwareDecode != 0 ? $"GPU · {s.Decoder}" : s.Decoder) : "—");
        SetStatus("camera", s.Camera switch
        {
            CameraState.InUse => "In use by an app",
            CameraState.Ready => "Ready (not in use)",
            _ => "Not available",
        }, s.Camera == CameraState.Unavailable ? ResourceBrush("SystemFillColorCriticalBrush") : null);
        SetStatus("faces", !streaming ? "—" : s.Faces < 0 ? (webcam ? "Not available on this PC" : "Not sent by this iPhone app") : s.Faces == 0 ? "None" : s.Faces.ToString());

        // Effects
        EffectsInfoBar.IsOpen = s.EffectsAvailable == 0;
        bool effects = s.EffectsAvailable != 0;
        OutlineInfoBar.Title = webcam ? "Can't find you in the picture" : "Update Velvet on your iPhone";
        OutlineInfoBar.Message = webcam
            ? Settings.Background.Length > 0 || Settings.BlurBackground
                ? "Reinstall Velvet to fix this. Until then your room stays hidden."
                : "Reinstall Velvet to use the studio light."
            : Settings.Background.Length > 0
            ? "This version can't find you in the picture yet, so people only see the background."
            : "This version can't find you in the picture yet, so the studio light can't shine on you.";
        OutlineInfoBar.IsOpen = streaming && effects && Engine.IsOutlineMissing();
        SlowInfoBar.IsOpen = streaming && webcam && Engine.IsEffectTooSlow();
        RetouchSwitch.IsEnabled = effects;
        bool noFaces = streaming && webcam && s.Faces < 0; // this PC can't look for them
        AutoFrameSwitch.IsEnabled = ResetFramingButton.IsEnabled = effects && !noFaces;
        if (AutoFrameSwitch.IsChecked != Settings.AutoFraming)
        {
            // "Frame me" / "Reset" turn following off.
            _initializing = true;
            AutoFrameSwitch.IsChecked = Settings.AutoFraming;
            _initializing = false;
        }
        FrameOnceButton.IsEnabled = effects && streaming && s.Faces != 0 && !noFaces;
        UpdateEffectControls();
        FaceStatus.Visibility = streaming ? Visibility.Visible : Visibility.Hidden; // keep its space
        string faces = s.Faces == 0 ? "No face detected" : s.Faces == 1 ? "Face detected" : $"{s.Faces} faces detected";
        FaceStatusText.Text = s.Faces < 0 ? (webcam ? "This PC can't look for faces" : "Update the iPhone app to enable face detection") : s.Framing switch
        {
            FramingState.Pending => "Looking for your face…",
            FramingState.Hold => "Framed. Reset zooms back out.",
            FramingState.Follow => s.Faces == 0 ? "Following: no face detected" : "Following your face",
            _ => faces,
        };
        FaceStatusIcon.Symbol = s.Framing switch
        {
            FramingState.Hold => SymbolRegular.ZoomFit24,
            FramingState.Follow => SymbolRegular.PersonSquare24,
            _ => s.Faces > 1 ? SymbolRegular.People24 : SymbolRegular.Person24,
        };

        OverlaysPanel.Tick(streaming);

        // Preview overlay
        LiveBadge.Visibility = streaming ? Visibility.Visible : Visibility.Collapsed;
        Overlay.Visibility = streaming ? Visibility.Collapsed : Visibility.Visible;
        if (s.State != _lastState)
        {
            _lastState = s.State;
            if (!streaming) ClearPreview();
        }
        if (!streaming)
        {
            OverlayTitle.Text = s.State switch
            {
                ConnectionState.Connecting => "Connecting…",
                ConnectionState.Reconnecting => "Reconnecting…",
                ConnectionState.Streaming => "Waiting for video…",
                _ => "No camera connected",
            };
            OverlayText.Text = s.State == ConnectionState.Idle
                ? "Open Velvet on your iPhone, or pick a webcam from the list."
                : s.Message;
        }
    }

    private Brush? TryBrush(string key) => TryFindResource(key) as Brush;

    private void UpdateDevices(EngineStatus s)
    {
        var devices = _controller.Devices;
        var current = DeviceCombo.ItemsSource as IReadOnlyList<DeviceItem>;
        _updatingDevices = true;
        try
        {
            if (current == null || !current.SequenceEqual(devices)) DeviceCombo.ItemsSource = devices;
            DeviceItem? connected = devices.FirstOrDefault(d => _controller.IsConnectedTo(d));
            if (!DeviceCombo.IsDropDownOpen && !Equals(DeviceCombo.SelectedItem, connected))
            {
                DeviceCombo.SelectedItem = connected;
            }
        }
        finally
        {
            _updatingDevices = false;
        }
        DevicePlaceholder.Text = "Select a device…";
        DevicePlaceholder.Visibility = DeviceCombo.SelectedItem == null ? Visibility.Visible : Visibility.Collapsed;
    }

    private void UpdateEffectControls()
    {
        FramingSlider.IsEnabled = AutoFrameSwitch.IsEnabled;
        RednessSlider.IsEnabled = SmoothingSlider.IsEnabled = RetouchSwitch.IsChecked == true && RetouchSwitch.IsEnabled;
        RednessValue.Text = $"{RednessSlider.Value:0} %";
        SmoothingValue.Text = $"{SmoothingSlider.Value:0} %";
    }

    private void UpdateFormatButton(EngineStatus s, bool streaming)
    {
        VideoFormat format = _controller.Format;
        FormatResolution.Text = format.ShortResolution;
        FormatFps.Text = $"{format.Fps}FPS";
        string tooltip = $"Camera format: {format.Label}. Click to change.";
        if (streaming && (s.Height != format.CaptureHeight || s.Fps < format.Fps - 5))
        {
            tooltip += s.Source == SourceKind.Webcam
                ? $"\nYour webcam sends {s.Width}×{s.Height} at {s.Fps} fps. It may not have the chosen format."
                : $"\nThe iPhone currently sends {s.Width}×{s.Height} at {s.Fps} fps " +
                       "(update the iPhone app, or this camera doesn't support the chosen format).";
        }
        FormatButton.ToolTip = tooltip;
    }

    private void OnFormatButtonClick(object sender, RoutedEventArgs e)
    {
        var menu = new ContextMenu { PlacementTarget = FormatButton, Placement = System.Windows.Controls.Primitives.PlacementMode.Bottom };
        menu.Items.Add(new MenuItem { Header = "Resolution", IsEnabled = false });
        foreach (VideoFormat format in VideoFormat.All)
        {
            bool current = format.Id == _controller.Format.Id;
            var item = new MenuItem
            {
                Header = format.Label,
                ToolTip = format.Description,
                Icon = new SymbolIcon { Symbol = current ? SymbolRegular.Checkmark24 : SymbolRegular.Video24, FontSize = 16 },
                FontWeight = current ? FontWeights.SemiBold : FontWeights.Normal,
            };
            item.Click += (_, _) => _controller.SetFormat(format);
            menu.Items.Add(item);
        }
        menu.Items.Add(new Separator());
        menu.Items.Add(new MenuItem
        {
            Header = "Apps already using the camera switch after\nthey turn their camera off and on.",
            IsEnabled = false,
            FontSize = 11,
        });
        menu.IsOpen = true;
    }

    // ----- Actions -----------------------------------------------------------------------------

    private void OnDeviceSelected(object sender, SelectionChangedEventArgs e)
    {
        if (_updatingDevices || _initializing) return;
        if (DeviceCombo.SelectedItem is DeviceItem device && !_controller.IsConnectedTo(device))
        {
            _controller.Connect(device);
        }
    }

    private void OnConnectToggleClick(object sender, RoutedEventArgs e)
    {
        if (_controller.Status.State != ConnectionState.Idle)
        {
            _controller.Disconnect();
        }
        else if (DeviceCombo.SelectedItem is DeviceItem device)
        {
            _controller.Connect(device);
        }
        else if (Settings.HasLastDevice)
        {
            _controller.ConnectToLast();
        }
    }

    private void OnRefreshClick(object sender, RoutedEventArgs e) => _controller.RefreshDevices();

    private void OnConnectByIpClick(object sender, RoutedEventArgs e) => SettingsRequested?.Invoke("Devices");

    private void OnSettingsClick(object sender, RoutedEventArgs e) => SettingsRequested?.Invoke("General");

    private void OnStatusPanelClick(object sender, RoutedEventArgs e)
    {
        Settings.ShowStatusPanel = StatusPanel.Visibility != Visibility.Visible;
        StatusPanel.Visibility = Settings.ShowStatusPanel ? Visibility.Visible : Visibility.Collapsed;
        _controller.ScheduleSave();
    }

    internal void SetStatusPanelVisible(bool visible) =>
        StatusPanel.Visibility = visible ? Visibility.Visible : Visibility.Collapsed;

    private void OnAutoFramingChanged(object sender, RoutedEventArgs e)
    {
        if (_initializing) return;
        Settings.AutoFraming = AutoFrameSwitch.IsChecked == true;
        LeaveLook();
        UpdateEffectControls();
        _controller.ApplyEffects(); // switching following off returns to the full picture
    }

    private void OnFramingChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (_initializing) return;
        Settings.Framing = (int)Math.Round(FramingSlider.Value);
        LeaveLook();
        _controller.ApplyEffects();
        // A framing made with "Frame me" is redone at the new tightness.
        if (_controller.Status.Framing == FramingState.Hold) _controller.FrameOnce();
    }

    private void OnFrameOnceClick(object sender, RoutedEventArgs e) => _controller.FrameOnce();

    private void OnResetFramingClick(object sender, RoutedEventArgs e) => _controller.ResetFraming();

    private void OnRetouchChanged(object sender, RoutedEventArgs e)
    {
        if (_initializing) return;
        Settings.RetouchEnabled = RetouchSwitch.IsChecked == true;
        LeaveLook();
        UpdateEffectControls();
        _controller.ApplyEffects();
    }

    private void OnRetouchSliderChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (_initializing) return;
        Settings.RednessReduction = (int)Math.Round(RednessSlider.Value);
        Settings.SkinSmoothing = (int)Math.Round(SmoothingSlider.Value);
        LeaveLook();
        UpdateEffectControls();
        _controller.ApplyEffects();
    }

    // ----- Looks and background --------------------------------------------------------------------

    /// <summary>Shows everything a look contains in the controls.</summary>
    private void LoadLookControls()
    {
        bool wasInitializing = _initializing;
        _initializing = true;
        AutoFrameSwitch.IsChecked = Settings.AutoFraming;
        FramingSlider.Value = Settings.Framing;
        RetouchSwitch.IsChecked = Settings.IsRetouchOn;
        RednessSlider.Value = Settings.RednessReduction;
        SmoothingSlider.Value = Settings.SkinSmoothing;
        LoadBackgroundControls();
        LoadLightControls();
        LoadPictureControls();
        LoadColorControls();
        _initializing = wasInitializing;
    }

    // ----- Colour ----------------------------------------------------------------------------------

    private void LoadColorControls()
    {
        bool wasInitializing = _initializing;
        _initializing = true;
        List<FilterItem> filters = FilterItem.All();
        FilterCombo.ItemsSource = filters;
        FilterCombo.SelectedItem = filters.Find(f => f.Id == Settings.Filter) ?? FilterItem.None;
        FilterStrengthSlider.Value = Settings.FilterStrength;
        ContrastSlider.Value = Settings.Contrast;
        SaturationSlider.Value = Settings.Saturation;
        VignetteSlider.Value = Settings.Vignette;
        _initializing = wasInitializing;
        UpdateColorControls();
    }

    private void UpdateColorControls()
    {
        var filter = FilterCombo.SelectedItem as FilterItem;
        DeleteFilterButton.IsEnabled = filter?.IsFile == true;
        FilterStrengthSlider.IsEnabled = filter != null && filter != FilterItem.None;
        FilterStrengthValue.Text = $"{Settings.FilterStrength} %";
        ContrastValue.Text = $"{Settings.Contrast:+0;-0;0}";
        SaturationValue.Text = $"{Settings.Saturation:+0;-0;0}";
        VignetteValue.Text = $"{Settings.Vignette} %";
    }

    private void OnFilterSelected(object sender, SelectionChangedEventArgs e)
    {
        if (_initializing || FilterCombo.SelectedItem is not FilterItem filter) return;
        FilterError.IsOpen = false;
        Settings.Filter = filter.Id;
        ColorChanged();
    }

    private void OnColorSliderChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (_initializing) return;
        Settings.FilterStrength = (int)Math.Round(FilterStrengthSlider.Value);
        Settings.Contrast = (int)Math.Round(ContrastSlider.Value);
        Settings.Saturation = (int)Math.Round(SaturationSlider.Value);
        Settings.Vignette = (int)Math.Round(VignetteSlider.Value);
        ColorChanged();
    }

    private void ColorChanged()
    {
        LeaveLook();
        UpdateColorControls();
        _controller.ApplyColor();
    }

    private void OnResetColorClick(object sender, RoutedEventArgs e)
    {
        Settings.Filter = "";
        Settings.FilterStrength = 100;
        Settings.Contrast = Settings.Saturation = Settings.Vignette = 0;
        FilterError.IsOpen = false;
        LoadColorControls();
        ColorChanged();
    }

    private void OnImportFilterClick(object sender, RoutedEventArgs e)
    {
        var dialog = new Microsoft.Win32.OpenFileDialog
        {
            Title = "Add colour grading files",
            Filter = "Colour grading files (*.cube)|*.cube|All files (*.*)|*.*",
            Multiselect = true,
        };
        if (dialog.ShowDialog(this) == true) ImportFilters(dialog.FileNames);
    }

    /// <summary>Adds the files and switches to the last one that works.</summary>
    private void ImportFilters(string[] files)
    {
        FilterItem? added = null;
        string? problem = null;
        foreach (string file in files)
        {
            FilterItem? filter = FilterItem.Import(file, out string? error);
            if (filter != null) added = filter;
            else problem = $"{System.IO.Path.GetFileName(file)}: {error}";
        }
        FilterError.Message = problem ?? "";
        FilterError.IsOpen = problem != null;
        if (added == null) return;
        Settings.Filter = added.Id;
        LoadColorControls();
        ColorChanged();
    }

    private void OnDeleteFilterClick(object sender, RoutedEventArgs e)
    {
        if (FilterCombo.SelectedItem is not FilterItem { IsFile: true } filter) return;
        filter.Delete();
        Settings.Filter = "";
        LoadColorControls();
        ColorChanged();
    }

    private void OnFileDragOver(object sender, DragEventArgs e)
    {
        e.Effects = e.Data.GetDataPresent(DataFormats.FileDrop) ? DragDropEffects.Copy : DragDropEffects.None;
        e.Handled = true;
    }

    private void OnFileDrop(object sender, DragEventArgs e)
    {
        if (e.Data.GetData(DataFormats.FileDrop) is not string[] files) return;
        string[] pictures = files.Where(BackgroundItem.IsPicture).ToArray(), others = files.Except(pictures).ToArray();
        if (pictures.Length > 0) ImportBackgrounds(pictures);
        if (others.Length > 0) ImportFilters(others);
    }

    /// <summary>On the preview, pictures become overlays; anything else is treated as on the rest of the window.</summary>
    private void OnOverlayDrop(object sender, DragEventArgs e)
    {
        if (e.Data.GetData(DataFormats.FileDrop) is not string[] files) return;
        e.Handled = true;
        string[] pictures = files.Where(OverlayPictures.IsPicture).ToArray(), others = files.Except(pictures).ToArray();
        if (pictures.Length > 0) OverlaysPanel.AddPictures(pictures, OverlaysCanvas.PictureSpot(e.GetPosition(OverlaysCanvas)));
        if (others.Length > 0) ImportFilters(others);
    }

    private void OnHelpClick(object sender, RoutedEventArgs e) => SettingsRequested?.Invoke("Help");

    /// <summary>Refills the list and selects a look (or none) without applying it.</summary>
    private void ShowLooks(Look? selected)
    {
        bool wasInitializing = _initializing;
        _initializing = true;
        LookCombo.ItemsSource = Settings.Looks.ToList();
        LookCombo.SelectedItem = selected;
        _initializing = wasInitializing;
        UpdateLookButtons();
    }

    private void UpdateLookButtons()
    {
        bool any = Settings.Looks.Count > 0;
        LookCombo.IsEnabled = any;
        LookPlaceholder.Text = any ? "Choose a look…" : "No saved looks yet";
        LookPlaceholder.Visibility = LookCombo.SelectedItem == null ? Visibility.Visible : Visibility.Collapsed;
        DeleteLookButton.IsEnabled = LookCombo.SelectedItem != null;
    }

    /// <summary>A setting was changed by hand, so the picture no longer matches the chosen look.</summary>
    private void LeaveLook()
    {
        if (LookCombo.SelectedItem != null) ShowLooks(null);
    }

    private void OnLookSelected(object sender, SelectionChangedEventArgs e)
    {
        if (_initializing || LookCombo.SelectedItem is not Look look) return;
        _controller.ApplyLook(look);
        LoadLookControls();
        UpdateEffectControls();
        UpdateLookButtons();
    }

    private void OnSaveLookClick(object sender, RoutedEventArgs e)
    {
        bool open = LookNamePanel.Visibility != Visibility.Visible;
        LookNamePanel.Visibility = open ? Visibility.Visible : Visibility.Collapsed;
        if (!open) return;
        LookNameBox.Text = (LookCombo.SelectedItem as Look)?.Name ?? "";
        LookNameBox.Focus();
        LookNameBox.SelectAll();
    }

    private void OnLookNameKeyDown(object sender, System.Windows.Input.KeyEventArgs e)
    {
        if (e.Key == System.Windows.Input.Key.Enter) SaveLook();
        else if (e.Key == System.Windows.Input.Key.Escape) LookNamePanel.Visibility = Visibility.Collapsed;
    }

    private void OnLookNameSaveClick(object sender, RoutedEventArgs e) => SaveLook();

    private void SaveLook()
    {
        if (string.IsNullOrWhiteSpace(LookNameBox.Text))
        {
            LookNameBox.Focus();
            return;
        }
        ShowLooks(_controller.SaveLook(LookNameBox.Text));
        LookNamePanel.Visibility = Visibility.Collapsed;
    }

    private void OnDeleteLookClick(object sender, RoutedEventArgs e)
    {
        if (LookCombo.SelectedItem is not Look look) return;
        _controller.DeleteLook(look);
        ShowLooks(null);
    }

    private void LoadBackgroundControls()
    {
        bool wasInitializing = _initializing;
        _initializing = true;
        List<BackgroundItem> items = BackgroundItem.All();
        string id = Settings.Background.Length > 0 ? Settings.Background : Settings.BlurBackground ? BackgroundItem.Blur.Id : "";
        BackgroundCombo.ItemsSource = items;
        BackgroundCombo.SelectedItem = items.Find(b => b.Id == id) ?? items.Find(b => b.Id == BackgroundItem.Fallback);
        BlurSlider.Value = Settings.BlurStrength;
        _initializing = wasInitializing;
        UpdateBackgroundControls();
    }

    private void UpdateBackgroundControls()
    {
        var item = BackgroundCombo.SelectedItem as BackgroundItem;
        DeleteBackgroundButton.IsEnabled = item?.IsFile == true;
        BlurPanel.Visibility = item == BackgroundItem.Blur ? Visibility.Visible : Visibility.Collapsed;
    }

    private void OnBackgroundSelected(object sender, SelectionChangedEventArgs e)
    {
        if (_initializing || BackgroundCombo.SelectedItem is not BackgroundItem item) return;
        BackgroundError.IsOpen = false;
        UseBackground(item);
    }

    private void UseBackground(BackgroundItem item)
    {
        Settings.BlurBackground = item == BackgroundItem.Blur;
        Settings.Background = item == BackgroundItem.Blur ? "" : item.Id;
        LeaveLook();
        UpdateBackgroundControls();
        _controller.ApplyBackground();
    }

    private void OnBlurSliderChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (_initializing) return;
        Settings.BlurStrength = (int)Math.Round(BlurSlider.Value);
        LeaveLook();
        _controller.ApplyBackground();
    }

    private void LoadLightControls()
    {
        bool wasInitializing = _initializing;
        _initializing = true;
        LightCombo.SelectedIndex = Math.Clamp(Settings.Light, 0, 3);
        LightStrengthSlider.Value = Settings.LightStrength;
        LightWarmthSlider.Value = Settings.LightWarmth;
        LightPanel.Visibility = Settings.Light > 0 ? Visibility.Visible : Visibility.Collapsed;
        _initializing = wasInitializing;
    }

    private void OnLightSelected(object sender, SelectionChangedEventArgs e)
    {
        if (_initializing || LightCombo.SelectedIndex < 0) return;
        Settings.Light = LightCombo.SelectedIndex;
        LightPanel.Visibility = Settings.Light > 0 ? Visibility.Visible : Visibility.Collapsed;
        LeaveLook();
        _controller.ApplyLight();
    }

    private void OnLightSliderChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (_initializing) return;
        Settings.LightStrength = (int)Math.Round(LightStrengthSlider.Value);
        Settings.LightWarmth = (int)Math.Round(LightWarmthSlider.Value);
        LeaveLook();
        _controller.ApplyLight();
    }

    private void OnImportBackgroundClick(object sender, RoutedEventArgs e)
    {
        var dialog = new Microsoft.Win32.OpenFileDialog
        {
            Title = "Add background pictures",
            Filter = "Pictures|*.jpg;*.jpeg;*.png;*.bmp;*.webp;*.heic;*.tif;*.tiff|All files (*.*)|*.*",
            Multiselect = true,
        };
        if (dialog.ShowDialog(this) == true) ImportBackgrounds(dialog.FileNames);
    }

    /// <summary>Adds the pictures and switches to the last one that works.</summary>
    private void ImportBackgrounds(string[] files)
    {
        BackgroundItem? added = null;
        string? problem = null;
        foreach (string file in files)
        {
            BackgroundItem? item = BackgroundItem.Import(file, out string? error);
            if (item != null) added = item;
            else problem = $"{System.IO.Path.GetFileName(file)}: {error}";
        }
        BackgroundError.Message = problem ?? "";
        BackgroundError.IsOpen = problem != null;
        if (added == null) return;
        UseBackground(added);
        LoadBackgroundControls();
    }

    private void OnDeleteBackgroundClick(object sender, RoutedEventArgs e)
    {
        if (BackgroundCombo.SelectedItem is not BackgroundItem { IsFile: true } item) return;
        item.Delete();
        Settings.Background = BackgroundItem.Fallback; // not the room: that would show it without asking
        LoadBackgroundControls();
        LeaveLook();
        _controller.ApplyBackground();
    }

    private void LoadPictureControls()
    {
        QualityCombo.SelectedIndex = Math.Clamp(Settings.PictureQuality, 0, QualityCombo.Items.Count - 1);
        LensCombo.SelectedIndex = Math.Clamp(Settings.Lens, 0, LensCombo.Items.Count - 1);
        BrightnessSlider.Value = Settings.Brightness;
        LockBrightnessSwitch.IsChecked = Settings.LockBrightness;
        AutoWarmthSwitch.IsChecked = Settings.AutoWarmth;
        WarmthSlider.Value = Settings.Warmth;
        WarmthSlider.IsEnabled = !Settings.AutoWarmth;
        FocusCombo.SelectedIndex = Settings.ManualFocus ? 2 : Settings.LockFocus ? 1 : 0;
        FocusSlider.Value = Settings.FocusDistance;
        FocusSlider.IsEnabled = Settings.ManualFocus;
    }

    private void SavePictureControls()
    {
        if (_initializing) return;
        Settings.PictureQuality = QualityCombo.SelectedIndex;
        Settings.Lens = LensCombo.SelectedIndex;
        Settings.Brightness = (int)Math.Round(BrightnessSlider.Value);
        Settings.LockBrightness = LockBrightnessSwitch.IsChecked == true;
        Settings.AutoWarmth = AutoWarmthSwitch.IsChecked == true;
        Settings.Warmth = (int)Math.Round(WarmthSlider.Value);
        Settings.LockFocus = FocusCombo.SelectedIndex == 1;
        Settings.ManualFocus = FocusCombo.SelectedIndex == 2;
        Settings.FocusDistance = (int)Math.Round(FocusSlider.Value);
        FocusSlider.IsEnabled = Settings.ManualFocus;
        WarmthSlider.IsEnabled = !Settings.AutoWarmth;
        LeaveLook();
        _controller.ApplyPicture();
    }

    private void OnPictureChanged(object sender, RoutedEventArgs e) => SavePictureControls();

    /// <summary>Focuses on the clicked spot and keeps that focus.</summary>
    private void OnPreviewClick(object sender, System.Windows.Input.MouseButtonEventArgs e)
    {
        if (LiveBadge.Visibility != Visibility.Visible || _controller.Status.Source == SourceKind.Webcam) return;
        FocusCombo.SelectedIndex = 1; // first, because it makes the iPhone focus by itself once more
        Point spot = e.GetPosition(PreviewImage);
        if (!Engine.FocusAt((float)(spot.X / PreviewImage.ActualWidth), (float)(spot.Y / PreviewImage.ActualHeight))) return;

        Point ring = e.GetPosition(PreviewHost);
        FocusRing.Margin = new Thickness(ring.X - FocusRing.Width / 2, ring.Y - FocusRing.Height / 2, 0, 0);
        FocusRing.BeginAnimation(OpacityProperty, new System.Windows.Media.Animation.DoubleAnimation(1, 0, TimeSpan.FromSeconds(1.2))
        {
            BeginTime = TimeSpan.FromSeconds(0.3),
        });
    }

    private void OnPictureComboChanged(object sender, SelectionChangedEventArgs e) => SavePictureControls();

    private void OnPictureSliderChanged(object sender, RoutedPropertyChangedEventArgs<double> e) => SavePictureControls();

    private void OnResetPictureClick(object sender, RoutedEventArgs e)
    {
        LeaveLook();
        _controller.ResetPicture();
        _initializing = true;
        LoadPictureControls();
        _initializing = false;
    }

    // ----- Badge ---------------------------------------------------------------------------------

    private void ShowBadgeNote() =>
        BadgeNote.Visibility = Settings.ShowBadge && !Settings.BadgeNoteSeen ? Visibility.Visible : Visibility.Collapsed;

    private void OnBadgeChanged(object sender, RoutedEventArgs e)
    {
        if (_initializing) return;
        Settings.BadgeNoteSeen = true;
        _controller.SetBadge(BadgeSwitch.IsChecked == true);
        ShowBadgeNote();
    }

    private void OnBadgeNoteOff(object sender, RoutedEventArgs e) => BadgeSwitch.IsChecked = false;

    private void OnBadgeNoteKeep(object sender, RoutedEventArgs e)
    {
        Settings.BadgeNoteSeen = true;
        _controller.ScheduleSave();
        ShowBadgeNote();
    }

    private void OnTransformChanged(object sender, RoutedEventArgs e)
    {
        if (_initializing) return;
        Settings.Mirror = MirrorToggle.IsChecked == true;
        Settings.Rotate180 = RotateToggle.IsChecked == true;
        _controller.ApplyEffects();
    }
}
