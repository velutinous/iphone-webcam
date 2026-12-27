using System.Windows;
using System.Windows.Controls;

namespace Velvet.Desktop.Pages;

public partial class AboutPage : Page
{
    public AboutPage()
    {
        InitializeComponent();
        VersionText.Text = $"Version {AppController.Version}";
    }

    private void OnSourceClick(object sender, RoutedEventArgs e) => App.OpenUrl(App.RepositoryUrl);
    private void OnHelpClick(object sender, RoutedEventArgs e) => App.OpenUrl(App.GuideUrl);
    private void OnEmailClick(object sender, RoutedEventArgs e) => App.EmailSupport();
    private void OnIssueClick(object sender, RoutedEventArgs e) => App.OpenUrl(App.RepositoryUrl + "/issues");
    private void OnLicenseClick(object sender, RoutedEventArgs e) => App.OpenUrl(App.RepositoryUrl + "/blob/main/LICENSE");
    private void OnWpfUiClick(object sender, RoutedEventArgs e) => App.OpenUrl("https://github.com/lepoco/wpfui");
}
