using SoulsFormats;
using System;
using System.Collections.Generic;
using System.IO;
using System.Text;
using System.Windows.Media.Imaging;
using static SoulsFormats.MCP;

namespace SekiroAPClient.Classes
{
    public class HintNotesHelper
    {
        private static Dictionary<int, int> hintItemIdToGoodIdMap = new Dictionary<int, int>
        {
            {2310, 20000}, // Shinobi Prosthetic
            {9010, 20001}, // Young Lord's Bell Charm
            {9403, 20002}, // Hidden Temple Key
            {9410, 20003}, // Ashina Requisitions Whistle
            {9409, 20004}, // Bell of Dispelling
            {9407, 20005}, // Abandoned Dungeon Key
            {9408, 20006}, // Ashina Depths Key
            {9406, 20007}, // Senpou Temple Key
            {9405, 20008}, // Gun Fort Shrine Key
            {2400, 20009}, // Mortal Blade
            {2500, 20010}, // Lotus of the Palace
            {2501, 20011}, // Shelter Stone
            {2502, 20012}, // Aromatic Branch
            {2420, 20013}, // Mibu Breathing Technique
            {9011, 20014}, // Father's Bell Charm
            {9404, 20015}, // Secret Passage Key
            {9000, 20016}  // Divine Dragon's Tears
        };

        private static Dictionary<int, int> hintItemIdToEventFlagId = new Dictionary<int, int>
        {
            {20000, 61101101}, // Shinobi Prosthetic
            {20001, 61101102}, // Young Lord's Bell Charm
            {20002, 61101103}, // Hidden Temple Key
            {20003, 61101104}, // Ashina Requisitions Whistle
            {20004, 61101105}, // Bell of Dispelling
            {20005, 61101106}, // Abandoned Dungeon Key
            {20006, 61101107}, // Ashina Depths Key
            {20007, 61101108}, // Senpou Temple Key
            {20008, 61101109}, // Gun Fort Shrine Key
            {20009, 61101110}, // Mortal Blade
            {20010, 61101111}, // Lotus of the Palace
            {20011, 61101112}, // Shelter Stone
            {20012, 61101113}, // Aromatic Branch
            {20013, 61101114}, // Mibu Breathing Technique
            {20014, 61101115}, // Father's Bell Charm
            {20015, 61101116}, // Secret Passage Key
            {20016, 61101117}  // Divine Dragon's Tears
        };
        
        private static string[] fmgsLangs = new string[] { "engus", "deude", "frafr", "itait", "jpnjp", "korkr", "polpl", "porbr", "rusru", "spaar", "spaes", "thath", "zhocn", "zhotw" };

        public static int GetHintItemIdFromGoodId(int goodsId)
        {
            return hintItemIdToGoodIdMap.TryGetValue(goodsId, out int hintItemId) ? hintItemId : -1;
        }

        public static int GetHintItemFlagId(int goodsId)
        {
            return hintItemIdToEventFlagId.TryGetValue(goodsId, out int flagId) ? flagId : -1;
        }



        public static async Task UpdateFMGs(int noteId, string description)
        {            
            foreach (var lang in fmgsLangs)
            {
                string msgPath = Path.Combine(App.Location, "randomizer", "msg", lang, "item.msgbnd.dcx");
                var msgBnd = BND4.Read(msgPath);
                var descriptionFile = msgBnd.Files.Single(f => Path.GetFileName(f.Name) == "アイテム説明.fmg");
                var descriptions = FMG.Read(descriptionFile.Bytes);

                var row = descriptions.Entries.FirstOrDefault(i => i.ID == noteId);
                if (row == null) continue;
                row.Text = description;
                descriptionFile.Bytes = descriptions.Write();
                byte[] msgBytes = msgBnd.Write();
                File.WriteAllBytes(msgPath + ".tmp", msgBytes);
                File.Move(msgPath + ".tmp", msgPath, true);
            }
        }
    }
}
