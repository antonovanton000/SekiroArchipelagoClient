using SekiroAPClient.ViewModels;
using System.Diagnostics;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media.Animation;
namespace SekiroAPClient.Views;

/// <summary>
/// Interaction logic for MainPage.xaml
/// </summary>
public partial class ConnectPage : Page
{   
    public ConnectPage()
    {
        InitializeComponent();
   
    }

    private void ComboBox_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (this.DataContext is ConnectViewModel vm)
        {
            vm.SaveSettings();
        }
    }
}
