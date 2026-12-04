using Archipelago.MultiClient.Net;
using Archipelago.MultiClient.Net.Enums;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using RandomizerCommon;
using SekiroAPClient.Classes;
using SekiroAPClient.Models;
using SekiroAPClient.Properties;
using SekiroAPClient.Views;
using System.Diagnostics;
using System.Drawing.Printing;
using System.IO;
using System.Net.Http;
using YamlDotNet.Serialization;
using static RandomizerCommon.EnemyAnnotations;
using Settings = SekiroAPClient.Properties.Settings;

namespace SekiroAPClient.ViewModels;

public partial class ConnectViewModel : MyBaseViewModel
{

    #region Constructor
    public ConnectViewModel()
    {
        ConnectModel = new ConnectModel()
        {
            RoomUrl = Settings.Default.RoomUrl,
            PlayerName = Settings.Default.PlayerName,
            Password = Settings.Default.Password
        };
        ConnectModel.PropertyChanged += ConnectModel_PropertyChanged;
        this.PropertyChanged += ConnectViewModel_PropertyChanged;
    }
    #endregion

    #region Properties

    public ConnectModel ConnectModel { get; set; } = default!;

    ArchipelagoSession? _currentSession;

    [ObservableProperty]
    string? notificationStatus;

    public bool IsDeveloperMode => App.IsDeveloperMode;

    [ObservableProperty]
    bool showUpdateNotification;


    [ObservableProperty]
    bool showSteamOptionsButton = false;

    [ObservableProperty]
    string version = "";

    [ObservableProperty]
    [NotifyPropertyChangedFor(nameof(IsOopsAll))]
    string selectedPreset = "";

    [ObservableProperty]
    string selectedEnemy = "";

    [ObservableProperty]
    List<string> presets = [];

    [ObservableProperty]
    List<string> enemiesList = [];

    public bool IsOopsAll => SelectedPreset == "Oops All";


    #endregion

    #region Appearring

    [RelayCommand]
    async Task Appearing()
    {
        Version = App.AppVersion;
        MainWindow.ShowTopButtons();
        Presets = GetPresetNames();
        EnemiesList = GetEnemiesNames();
        SelectedPreset = string.IsNullOrEmpty(Properties.Settings.Default.SelectedPreset) ? "None" : Properties.Settings.Default.SelectedPreset;
        SelectedEnemy = Properties.Settings.Default.SelectedEnemy;


        if (App.PipeServer.IsTcpTransport)
        {
            ShowSteamOptionsButton = true;                        
        }
        await CheckForUpdate();
    }

    #endregion

    #region Commands

    [RelayCommand]
    void GoToDebugPage()
    {
        if (!App.IsDeveloperMode)
            return;

        MainWindow.NavigateTo(new DebugPage() { DataContext = new DebugViewModel() });
    }

    [RelayCommand]
    void GoToRandomizerOptionsPage() => MainWindow.NavigateTo(new RandomizerOptionsPage() { DataContext = new RandomizerOptionsViewModel() });

    [RelayCommand]
    void ShowSteamOptionsPage()
    {
        if (App.PipeServer.IsTcpTransport)
        {
            var window = new SteamLaunchOptionsWindow
            {
                Owner = App.Current.MainWindow
            };
            window.ShowDialog();            
        }
    }

    [RelayCommand]
    async Task Connect()
    {
        IsBusy = true;
        try
        {
            _currentSession = ArchipelagoSessionFactory.CreateSession(ConnectModel.RoomUrl.Trim());
            NotificationStatus = $"Connecting to {ConnectModel.RoomUrl}";
            var roomInfo = await _currentSession.ConnectAsync();
            if (roomInfo != null)
            {
                if (!roomInfo.Games.Any(i => i == ConnectModel.GameName))
                {
                    MainWindow.ShowToast(new ToastInfo() { ToastType = ToastType.Error, Title = "Error", Detail = "Room dose not have Sekiro Game!" });
                    return;
                }
                NotificationStatus = $"Try to login as {ConnectModel.PlayerName}";                
                var loginResult = await _currentSession.LoginAsync(ConnectModel.GameName, ConnectModel.PlayerName, ItemsHandlingFlags.IncludeOwnItems | ItemsHandlingFlags.IncludeStartingInventory, password: ConnectModel.Password);
                if (!loginResult.Successful)
                {                    
                    MainWindow.ShowToast(new ToastInfo() { ToastType = ToastType.Error, Title = "Error", Detail = "Player Name or Password invalid!" });
                    return;
                }
                App.SetActiveSession(_currentSession);
                SaveSettings();
                ConnectModel.PropertyChanged -= ConnectModel_PropertyChanged;
                this.PropertyChanged -= ConnectViewModel_PropertyChanged;
                MainWindow.NavigateTo(new RoomPage() { DataContext = new RoomViewModel(_currentSession, ConnectModel.Password) });

            }
        }    
        catch (UriFormatException ex)
        {
            MainWindow.ShowToast(new ToastInfo() { ToastType = ToastType.Error, Title = "Error", Detail = "Room address is incorrrect!" });
        }
        catch (Exception ex)
        {            
            MainWindow.ShowToast(new ToastInfo() { ToastType = ToastType.Error, Title = "Error", Detail = "Connection failed!" });
        }
        finally
        {
            IsBusy = false;
        }

    }

    [RelayCommand]
    void DismissUpdate() => ShowUpdateNotification = false;

    [RelayCommand]
    void StartUpdate()
    {
        Process.Start("AppUpdater.exe", App.PipeServer.IsTcpTransport ? "--linux" : "--windows");
        App.Current.Shutdown();
    }

    #endregion

    #region Update Check

    async Task CheckForUpdate()
    {
        try
        {
            using var http = new HttpClient();
            var provider = new GitHubReleaseProvider(http, "antonovanton000", "SekiroArchipelagoClient");

            var stable = await provider.GetLatestAsync(includePrerelease: false, assetName: "randomizerAP");

            var appVersion = System.Version.Parse(App.AppVersion);

            if (stable == null)
            {
                return;
            }

            var latestVersion = stable?.Version;
            if (latestVersion == null) return;

            if (latestVersion > appVersion)
            {
                ShowUpdateNotification = true;
            }
        }
        catch (Exception ex)
        {

        }
    }

    #endregion

    #region Methods

    public void SaveSettings()
    {
        Settings.Default.RoomUrl = ConnectModel.RoomUrl;
        Settings.Default.PlayerName = ConnectModel.PlayerName;
        Settings.Default.Password = ConnectModel.Password;
        Settings.Default.SelectedPreset = SelectedPreset == "None" ? "" : SelectedPreset;
        Settings.Default.SelectedEnemy = SelectedPreset == "Oops All" ? SelectedEnemy : "";
        Settings.Default.Save();
    }

    private void ConnectModel_PropertyChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(ConnectModel.RoomUrl))
            Settings.Default.RoomUrl = ConnectModel.RoomUrl;

        if (e.PropertyName == nameof(ConnectModel.PlayerName))
            Settings.Default.PlayerName = ConnectModel.PlayerName;

        if (e.PropertyName == nameof(ConnectModel.Password))
            Settings.Default.Password = ConnectModel.Password;

        Settings.Default.Save();
    }

    private void ConnectViewModel_PropertyChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(SelectedPreset))
            Settings.Default.SelectedPreset = SelectedPreset;

        if (e.PropertyName == nameof(SelectedEnemy))
            Settings.Default.SelectedEnemy = SelectedEnemy;

        Settings.Default.Save();
    }

    public List<string> GetPresetNames()
    {
        List<string> ret = new List<string>();
        if (Directory.Exists("presets"))
        {
            ret = Directory.GetFiles("presets", "*.txt").Select(p => Path.GetFileNameWithoutExtension(p)).ToList();
            ret.Remove("Readme");            
            ret.Remove("Template");
            ret.Sort();
        }
        ret.Insert(0, "None");
        return ret;
    }

    public List<string> GetEnemiesNames()
    {
        List<string> enemyNames = new List<string>();
        try
        {
            EnemyAnnotations ann;
            IDeserializer deserializer = new DeserializerBuilder().Build();
            using (var reader = File.OpenText($"dists/Base/enemy.txt"))
            {
                ann = deserializer.Deserialize<EnemyAnnotations>(reader);
            }
            HashSet<string> singletons = ann.Singletons == null ? new HashSet<string>() : new HashSet<string>(ann.Singletons);
            foreach (EnemyCategory cat in ann.Categories)
            {
                if (cat.Name == null || cat.Hidden || singletons.Contains(cat.Name)) continue;
                enemyNames.Add(cat.Name);
                foreach (string subname in new[] { cat.Partition, cat.Partial, cat.Instance }.Where(g => g != null).SelectMany(g => g))
                {
                    if (singletons.Contains(subname)) continue;
                    enemyNames.Add("- " + subname);
                }
            }
        }
        catch (Exception)
        {

        }
        return enemyNames;
    }

    #endregion
}
