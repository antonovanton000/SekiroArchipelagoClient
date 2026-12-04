using Archipelago.MultiClient.Net.Colors;
using System;
using System.Collections.Generic;
using System.Windows.Media;
using System.Text;

namespace SekiroAPClient.Classes
{
    public class ArchipelagoPalleteCreator
    {

        public static Palette<string> ArchipelagoPallet = new Palette<string>(
            "apDefaultBrush", new Dictionary<PaletteColor, string>()
            {
                [PaletteColor.White] = "apWhiteBrush",
                [PaletteColor.Black] = "apBlackBrush",
                [PaletteColor.Magenta] = "apMagentaBrush",
                [PaletteColor.Cyan] = "apCyanBrush",
                [PaletteColor.Plum] = "apPlumBrush",
                [PaletteColor.Green] = "apGreenBrush",
                [PaletteColor.Red] = "apRedBrush",
                [PaletteColor.Blue] = "apBlueBrush",
                [PaletteColor.Salmon] = "apSalmonBrush",
                [PaletteColor.Yellow] = "apYellowBrush",
                [PaletteColor.SlateBlue] = "apSlateBlueBrush"
            }
        );        
    }
}
