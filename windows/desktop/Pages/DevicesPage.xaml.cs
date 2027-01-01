using System.Linq;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;

namespace Velvet.Desktop.Pages;

public partial class DevicesPage : Page
{
    private readonly bool _initializing;

    public DevicesPage()
    {
        InitializeComponent();
        _initializing = true;
        Settings settings = App.Controller.Settings;
        AutoReconnectSwitch.IsChecked = settings.AutoReconnect;
        if (string.IsNullOrEmpty(settings.LastDeviceName)) AddressBox.Text = settings.LastAddress;
        _initializing = false;

        Loaded += (_, _) =>
        {
            App.Controller.Updated += Refresh;
            Refresh();
        };
        Unloaded += (_, _) => App.Controller.Updated -= Refresh;
    }

    private void Refresh()
    {
        EngineStatus s = App.Controller.Status;
        bool active = s.State != ConnectionState.Idle;
        string phone = !string.IsNullOrEmpty(s.DeviceName) ? s.DeviceName : s.Address;
        CurrentDeviceTitle.Text = active ? phone : "No camera connected";
        CurrentDeviceText.Text = s.State switch
        {
            ConnectionState.Streaming when s.Source == SourceKind.Webcam => "Streaming from this webcam",
            ConnectionState.Streaming => s.Address == DeviceItem.Cable.Address ? "Streaming over the cable" : $"Streaming from {s.Address}",
            ConnectionState.Connecting or ConnectionState.Reconnecting => s.Message,
            _ => "Select an iPhone or webcam in the main window, or connect to an iPhone by IP address below.",
        };
        DisconnectButton.IsEnabled = active;

        int webcams = App.Controller.Devices.Count(d => d.IsWebcam);
        // Without the cable, which is always listed, except right after "Search again"
        int count = App.Controller.Devices.Count(d => !d.IsWebcam && d != DeviceItem.Cable);
        string phones = count switch
        {
            0 => "No iPhones found yet. Open the Velvet app on the same Wi-Fi, or use the cable.",
            1 => "1 iPhone found on your network.",
            _ => $"{count} iPhones found on your network.",
        };
        DiscoveryText.Text = phones + (webcams == 0 ? " No webcams found." : webcams == 1 ? " 1 webcam found." : $" {webcams} webcams found.");
    }

    private void Connect()
    {
        string? error = App.Controller.ConnectByAddress(AddressBox.Text);
        AddressError.Message = error ?? "";
        AddressError.IsOpen = error != null;
    }

    private void OnConnectClick(object sender, RoutedEventArgs e) => Connect();

    private void OnAddressKeyDown(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Enter) Connect();
    }

    private void OnDisconnectClick(object sender, RoutedEventArgs e) => App.Controller.Disconnect();

    private void OnRefreshClick(object sender, RoutedEventArgs e) => App.Controller.RefreshDevices();

    private void OnAutoReconnectChanged(object sender, RoutedEventArgs e)
    {
        if (_initializing) return;
        App.Controller.SetAutoReconnect(AutoReconnectSwitch.IsChecked == true);
    }

    private void OnInstructionsClick(object sender, RoutedEventArgs e) => App.OpenUrl(App.ReadmeUrl + "#install-on-iphone");
}
