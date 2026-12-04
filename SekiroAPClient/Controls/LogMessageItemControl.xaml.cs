using Archipelago.MultiClient.Net.Colors;
using SekiroAPClient.Classes;
using SekiroAPClient.Models;
using System;
using System.Collections.Generic;
using System.Text;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Data;
using System.Windows.Documents;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Navigation;
using System.Windows.Shapes;

namespace SekiroAPClient.Controls
{
    /// <summary>
    /// Interaction logic for LogMessageItemControl.xaml
    /// </summary>
    public partial class LogMessageItemControl : UserControl
    {
        public LogMessageItemControl()
        {
            InitializeComponent();
        }

        public ClientLogMessage LogMessage
        {
            get { return (ClientLogMessage)GetValue(LogMessageProperty); }
            set { SetValue(LogMessageProperty, value); }
        }

        // Using a DependencyProperty as the backing store for Message.  This enables animation, styling, binding, etc...
        public static readonly DependencyProperty LogMessageProperty =
            DependencyProperty.Register(nameof(LogMessage), typeof(ClientLogMessage), typeof(LogMessageItemControl), new PropertyMetadata(null, OnLogMessageChangedCallBack));


        private static void OnLogMessageChangedCallBack(DependencyObject sender, DependencyPropertyChangedEventArgs e)
        {
            if (sender is LogMessageItemControl control)
            {
                if (e.NewValue is ClientLogMessage newLogMessage)
                {
                    if (!newLogMessage.IsInternalMessage)
                    {
                        control.BuildArchipelagoMessage(newLogMessage);
                    }
                }
            }
        }


        private void BuildArchipelagoMessage(ClientLogMessage logMessage)
        {
            if (logMessage.ArchipelagoLogMessage is null)
                return;
         
            var messageParts = logMessage.ArchipelagoLogMessage.Parts;
            tblExt.Inlines.Clear();
            
            foreach (var part in messageParts)
            {
                var run = new Run(part.Text);
                var color = part.GetColor<string>(ArchipelagoPalleteCreator.ArchipelagoPallet);
                run.SetResourceReference(Run.ForegroundProperty, color);
                tblExt.Inlines.Add(run);                
            }
        }

    }
}
