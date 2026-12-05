using RandomizerCommon;
using System;
using System.Collections.Generic;
using System.Text;

namespace SekiroAPClient.Randomizer
{
    public class SpEffectCustomizer
    {

        public record TrapSpEffectDuration(int SpEffectId, int difficulty, int duration);

        private static List<TrapSpEffectDuration> trapSpEffectDurations = new List<TrapSpEffectDuration>()
        {                        
            new TrapSpEffectDuration(9503, 2, 30), //Anti Heal
            new TrapSpEffectDuration(3052, 2, 30), //Die Once
            new TrapSpEffectDuration(3362, 2, 30), //Frailty

            new TrapSpEffectDuration(9503, 3, 45), //Anti Heal
            new TrapSpEffectDuration(3052, 3, 45), //Die Once
            new TrapSpEffectDuration(3362, 3, 45), //Frailty
            new TrapSpEffectDuration(9622, 3, 15), //Enfeeble

            new TrapSpEffectDuration(9503, 4, 60), //Anti Heal
            new TrapSpEffectDuration(3052, 4, 60), //Die Once
            new TrapSpEffectDuration(3362, 4, 60), //Frailty
            new TrapSpEffectDuration(9622, 4, 30), //Enfeeble

            new TrapSpEffectDuration(3532, 3, 30), //Weakness
            new TrapSpEffectDuration(108901, 3, 30), //Broken Sword
            
            new TrapSpEffectDuration(3532, 4, 60), //Weakness
            new TrapSpEffectDuration(108901, 4, 60), //Broken Sword
        };

        public static void AdjustDurration(GameData game, RandomizerOptions opt)
        {
            var difficulty = opt["trap_easy"] ? 1 : opt["trap_medium"] ? 2 : opt["trap_hard"] ? 3 : opt["trap_veryhard"] ? 4 : 0;
            var spEffects = trapSpEffectDurations.Where(x => x.difficulty == difficulty);

            foreach (var spEffect in spEffects) 
            {
                var spEffectRow = game.Params["SpEffectParam"].Rows.FirstOrDefault(i => i.ID == spEffect.SpEffectId);
                if (spEffectRow != null)
                {
                    var cell = spEffectRow.Cells.FirstOrDefault(i => i.Def.DisplayName == "effectEndurance");
                    if (cell!= null)
                        cell.Value = spEffect.duration;
                }
            }
        }
    }
}
