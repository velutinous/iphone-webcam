using System;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace Velvet.Desktop.Pages;

public partial class MicrophonePage : Page
{
    private readonly bool _initializing;
    private readonly DispatcherTimer _timer = new() { Interval = TimeSpan.FromMilliseconds(100) };

    public MicrophonePage()
    {
        InitializeComponent();
        _initializing = true;
        Settings settings = App.Controller.Settings;
        UseSwitch.IsChecked = settings.UseMicrophone;
        MuteSwitch.IsChecked = settings.MuteMicrophone;
        _initializing = false;

        _timer.Tick += (_, _) => Refresh();
        Loaded += (_, _) =>
        {
            Refresh();
            _timer.Start();
        };
        Unloaded += (_, _) => _timer.Stop();
    }

    private void Refresh()
    {
        EngineMicrophone microphone = Engine.GetMicrophone();
        bool streaming = App.Controller.Status.State == ConnectionState.Streaming;
        // Loudness as people hear it: the bar covers the top 60 dB.
        LevelBar.Value = microphone.Level > 0 ? Math.Clamp(1 + Math.Log10(microphone.Level) / 3, 0, 1) : 0;
        bool webcam = App.Controller.Status.Source == SourceKind.Webcam;
        CableCard.Visibility = microphone.State == MicrophoneState.NoCable && !webcam ? Visibility.Visible : Visibility.Collapsed;
        (StateTitle.Text, StateText.Text) = webcam
            ? ("Needs an iPhone", "Pick your webcam's microphone directly in Discord or your other app.")
            : microphone.State switch
        {
            MicrophoneState.NoCable => ("VB-CABLE is missing", "Install it, restart your PC, and the microphone starts by itself."),
            MicrophoneState.Waiting when !streaming => ("Waiting for your iPhone", "Open Velvet on your iPhone and connect."),
            MicrophoneState.Waiting => ("No sound from your iPhone yet", "Allow the microphone if your iPhone asks. If nothing happens, update Velvet on your iPhone."),
            MicrophoneState.NotAllowed => ("Not allowed on your iPhone", "On your iPhone, open Settings, find Velvet and turn on Microphone."),
            MicrophoneState.On when App.Controller.Settings.MuteMicrophone => ("Muted", "Other people can't hear you."),
            MicrophoneState.On => ("Working", "Speak, and the bar moves."),
            _ => ("Off", "Your iPhone isn't recording."),
        };
    }

    private void OnChanged(object sender, RoutedEventArgs e)
    {
        if (_initializing) return;
        App.Controller.Settings.UseMicrophone = UseSwitch.IsChecked == true;
        App.Controller.Settings.MuteMicrophone = MuteSwitch.IsChecked == true;
        App.Controller.ApplyMicrophone();
        Refresh();
    }

    private void OnCableClick(object sender, RoutedEventArgs e) => App.OpenUrl("https://vb-audio.com/Cable/");
}
