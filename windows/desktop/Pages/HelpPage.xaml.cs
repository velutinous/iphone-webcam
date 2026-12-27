using System.Windows;
using System.Windows.Controls;

namespace Velvet.Desktop.Pages;

public partial class HelpPage : Page
{
    public HelpPage() => InitializeComponent();

    private void OnGuideClick(object sender, RoutedEventArgs e) => App.OpenUrl(App.GuideUrl);
    private void OnColorGuideClick(object sender, RoutedEventArgs e) => App.OpenUrl(App.GuideUrl + "#colour-grading-files-luts");
    private void OnEmailClick(object sender, RoutedEventArgs e) => App.EmailSupport();
}
