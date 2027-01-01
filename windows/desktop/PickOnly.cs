using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;

namespace Velvet.Desktop;

/// <summary>Makes a list select only what's picked in the open list. By itself, a closed ComboBox also changes
/// with the mouse wheel, the arrow keys and letters; for cameras that would turn one on by accident.</summary>
internal static class PickOnly
{
    public static void Apply(ComboBox box)
    {
        box.IsTextSearchEnabled = false;
        box.PreviewMouseWheel += (_, e) =>
        {
            if (box.IsDropDownOpen) return;
            e.Handled = true;
            // The panel around it still scrolls.
            (box.Parent as UIElement)?.RaiseEvent(new MouseWheelEventArgs(e.MouseDevice, e.Timestamp, e.Delta) { RoutedEvent = UIElement.MouseWheelEvent });
        };
        box.PreviewKeyDown += (_, e) =>
        {
            if (box.IsDropDownOpen) return;
            if (e.Key is not (Key.Up or Key.Down or Key.Left or Key.Right or Key.Home or Key.End or Key.PageUp or Key.PageDown)) return;
            e.Handled = true;
            box.IsDropDownOpen = true;
        };
    }
}
