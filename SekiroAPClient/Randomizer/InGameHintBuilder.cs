using Archipelago.MultiClient.Net.Models;
using System;
using System.Collections.Generic;
using System.DirectoryServices.ActiveDirectory;
using System.Runtime.Intrinsics.Arm;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Windows.Automation.Text;
using System.Windows.Media.Imaging;
using YamlDotNet.Core.Tokens;
using static SoulsFormats.PARAM;

namespace SekiroAPClient.Randomizer
{
    public class InGameHintBuilder
    {

        [Flags]
        public enum LocationTraits
        {
            None = 0,
            Chest = 1,
            Underwater = 2,
            Shop = 4,
            BossReward = 8,
            MinibossReward = 16,
            NpcReward = 32
        }

        public enum HintKind { Overview, Detail, Empty }

        // IsProgression must be obtained by testing the AP Advancement bit, not equality.
        // Traits describe the final location, not the original item or an inferred name.
        public sealed record Placement(long LocationId, string Region, int RecipientSlot,
            string RecipientName, bool IsProgression, LocationTraits Traits = LocationTraits.None);

        public sealed record Hint(int NoteId, string Region, HintKind Kind,
            LocationTraits Detail, IReadOnlyList<int> RecipientSlots,
            IReadOnlyList<long> EvidenceLocationIds, string Text);

        private sealed record Note(int Id, string[] Regions, string Frame,
            string Overview, string Detail, string Empty);

        private static readonly Dictionary<string, string> RegionNames = new(StringComparer.Ordinal)
        {
            ["AO"] = "Ashina Outskirts",
            ["AO/C"] = "Ashina Outskirts (Central Forces)",
            ["HE"] = "Hirata Estate",
            ["SV"] = "Sunken Valley",
            ["SVP"] = "Sunken Valley Passage",
            ["AD"] = "Abandoned Dungeon",
            ["PP"] = "Poison Pool",
            ["AC"] = "Ashina Castle",
            ["AR"] = "Ashina Reservoir",
            ["AC/I"] = "Ashina Castle (Interior Ministry)",
            ["AC/C"] = "Ashina Castle (Central Forces)",
            ["AR/C"] = "Ashina Reservoir (Central Forces)",
            ["ST"] = "Senpou Temple",            
            ["HF"] = "Hidden Forest",
            ["MV"] = "Mibu Village",
            ["FP"] = "Fountainhead Palace"
        };

        private static readonly Note[] Notes =
        [
            new(12000000, ["AO", "AO/C", "HE"],
                "{CurrentPlayer}! Turn back if you value your life.\nYou can't behead the headless.\n\n{HintText}",
                "Seek {RegionName} instead.\nTreasures of great value to {PlayerNames} are rumoured to lie there.",
                "Seek {RegionName} instead.\n{SearchInstruction}\nWhat you find may be of great value to {PlayerNames}.",
                "Nor should you seek your fortune in {RegionName}.\nNo treasure there will help you or your fellow travellers advance."),
            new(12000331, ["SV", "SVP", "HE"],
                "Shinobi Escape Route\nLeads to Demon Bell\n\nThere is a hand-written note scribbled below: \"{CurrentPlayer}, {HintText}\"",
                "word has reached me of treasures in {RegionName},\nprecious to {PlayerNames}.",
                "if you pass through {RegionName}, {SearchInstruction}\nThere is something precious to {PlayerNames} to be found that way.",
                "I found no treasure in {RegionName} that would further any of our journeys.\nSeek your fortune elsewhere."),
            new(12000021, ["AD", "PP"],
                "Here lie the vassals of an ancient Clan, executed after a great rebellion.\n\n{HintText}\n\nMay their spirits rest.",
                "Their last writings speak of treasures in {RegionName},\nprecious to {PlayerNames}.",
                "Their last writings offer counsel to those bound for {RegionName}:\n\"{SearchInstruction}\"\nA clue to something precious to {PlayerNames}.",
                "Their last writings speak of {RegionName}.\nNo treasure there could further the journeys of those who came seeking."),
            new(12000011, ["AC", "AR", "AC/I", "AC/C", "AR/C"],
                "Ghosts from other worlds once lurked in these lands.\nTheir presence bestowed upon this world strange artifacts.\n\n{HintText}",
                "An old account places such relics in {RegionName}.\nThey hold great value for {PlayerNames}.",
                "An old account offers a clue to a relic in {RegionName}:\n\"{SearchInstruction}\"\nIt holds great value for {PlayerNames}.",
                "The account mentions {RegionName}, but records no relic there that could further any traveller's journey."),
            new(12000341, ["ST", "HE", "AR", "AD"],
                "{CurrentPlayer}! Do not ring this bell.\nInviting misfortune is an act of virtue,\nbut only the stoutest of heart should ever consider it.\n\n{HintText}",
                "Seek {RegionName} instead.\nTreasures precious to {PlayerNames} await discovery there.",
                "Seek your fortune in {RegionName}.\n{SearchInstruction}\nSomething precious to {PlayerNames} awaits those who heed this counsel.",
                "Yet {RegionName} offers no such fortune.\nNo treasure there will further your journey or those of your companions."),
            new(12000311, ["HF", "MV", "ST"], "{CurrentPlayer},\n\n{HintText}",
                "Word has reached me of treasures in {RegionName}, precious to {PlayerNames}.\n\nI thought you should know.",
                "I heard of something in {RegionName} that would be precious to {PlayerNames}.\n\n{SearchInstruction}\nMay this spare you a fruitless search.",
                "I have had word from {RegionName}.\nThere are no treasures there that would help any of us advance.\n\nPerhaps our efforts are better spent elsewhere."),
            new(12000291, ["FP", "AC/I", "AC/C", "AR/C"],
                "Shelter stones such as this are an auspicious omen, sweetly scented for a bridal offering.\n\n{HintText}\n\nThe palanquin awaits with open arms.",
                "May fortune guide those who seek treasures for {PlayerNames} to {RegionName}.",
                "For those seeking fortune in {RegionName}, the old counsel reads:\n\"{SearchInstruction}\"\nThere lies something precious to {PlayerNames}.",
                "Yet not every road bears a fortunate gift.\nIn {RegionName}, no treasure awaits that would further any traveller's journey."),
            new(12000241, ["SV", "SVP", "HF", "MV", "HE"], "{HintText}",
                "Word from {RegionName}:\ntreasures of value to {PlayerNames}\nhave been sighted.",
                "Word from {RegionName}:\n{SearchInstruction} Something valuable to {PlayerNames} awaits.",
                "Word from {RegionName}:\nno treasures of importance to any traveller's progress.")
        ];

        private static readonly (LocationTraits Traits, string Text)[] Instructions =
        [
            (LocationTraits.Chest, "Search the treasure chests."),
            (LocationTraits.Underwater, "Search beneath the waters."),
            (LocationTraits.Chest | LocationTraits.Underwater, "Search the chests beneath the waters."),
            (LocationTraits.Shop, "Look among the merchants' wares."),
            (LocationTraits.BossReward, "Seek the reward for felling a mighty foe."),
            (LocationTraits.MinibossReward, "Seek the reward for defeating a lesser foe."),
            (LocationTraits.NpcReward, "Seek the reward given by another.")
        ];

        public static string NormalizeRegion(string region) => region switch
        {
            "FP1" or "FP2" => "FP",
            "HE1" or "HE2" => "HE",
            _ => region
        };


        public static IReadOnlyList<Hint> Generate(string roomSeed, int slot, string currentPlayer,
            IEnumerable<Placement> placements, IEnumerable<long> expectedLocationIds)
        {
            var all = placements.OrderBy(p => p.LocationId).ToArray();
            var expected = expectedLocationIds.ToHashSet();
            if (all.Select(p => p.LocationId).Distinct().Count() != all.Length ||
                !expected.SetEquals(all.Select(p => p.LocationId)))
                throw new ArgumentException("Placements must contain each expected local location exactly once.");
            if (all.Any(p => string.IsNullOrWhiteSpace(p.Region) || string.IsNullOrWhiteSpace(p.RecipientName)))
                throw new ArgumentException("Every placement needs a region and recipient name.");
            if (all.GroupBy(p => p.RecipientSlot).Any(g => g.Select(p => p.RecipientName).Distinct().Count() != 1))
                throw new ArgumentException("A recipient slot must have one consistent display name.");

            var usedRegions = new HashSet<string>(StringComparer.Ordinal);
            var usedFacts = new HashSet<(string Region, HintKind Kind, LocationTraits Detail, bool Foreign)>();
            var result = new List<Hint>();
            var order = Notes.ToList();
            var orderRandom = new StableRandom(roomSeed, slot, 0);
            for (int i = order.Count - 1; i > 0; i--)
            {
                int j = orderRandom.Next(i + 1);
                (order[i], order[j]) = (order[j], order[i]);
            }

            foreach (var note in order)
            {
                var random = new StableRandom(roomSeed, slot, note.Id);
                var candidates = new List<(string Region, HintKind Kind, LocationTraits Detail,
                    bool Foreign, Placement[] Evidence, string Instruction)>();
                foreach (string candidateRegion in note.Regions)
                {
                    var regional = all.Where(p => NormalizeRegion(p.Region) == candidateRegion).ToArray();
                    var important = regional.Where(p => p.IsProgression).ToArray();
                    if (important.Length == 0)
                        candidates.Add((candidateRegion, HintKind.Empty, LocationTraits.None, false, regional, ""));
                    foreach (bool foreign in new[] { true, false })
                    {
                        var relevant = important.Where(p => (p.RecipientSlot != slot) == foreign).ToArray();
                        if (relevant.Length == 0) continue;
                        candidates.Add((candidateRegion, HintKind.Overview, LocationTraits.None, foreign, relevant, ""));
                        foreach (var instruction in Instructions)
                        {
                            var evidenceItems = relevant.Where(p => (p.Traits & instruction.Traits) == instruction.Traits).ToArray();
                            if (evidenceItems.Length > 0)
                                candidates.Add((candidateRegion, HintKind.Detail, instruction.Traits, foreign, evidenceItems, instruction.Text));
                        }
                    }
                }

                var ranked = candidates.Select(c => (Candidate: c, Rank:
                    usedFacts.Contains((c.Region, c.Kind, c.Detail, c.Foreign)) ? 2 : c.Foreign ? 0 : 1)).ToArray();
                int bestRank = ranked.Min(c => c.Rank);
                var eligible = ranked.Where(c => c.Rank == bestRank).Select(c => c.Candidate).ToArray();
                var regions = note.Regions.Where(r => eligible.Any(c => c.Region == r)).ToArray();
                var unusedRegions = regions.Where(r => !usedRegions.Contains(r)).ToArray();
                if (unusedRegions.Length > 0) regions = unusedRegions;
                string region = regions[random.Next(regions.Length)];
                usedRegions.Add(region);
                var regionalCandidates = eligible.Where(c => c.Region == region).ToArray();
                var kinds = regionalCandidates.Select(c => c.Kind).Distinct().ToArray();
                var kind = kinds[random.Next(kinds.Length)];
                var choices = regionalCandidates.Where(c => c.Kind == kind).ToArray();
                var selected = choices[random.Next(choices.Length)];
                var detail = selected.Detail;
                var evidence = selected.Evidence;
                string instructionText = selected.Instruction;
                usedFacts.Add((region, kind, detail, selected.Foreign));
                var recipients = (kind == HintKind.Empty ? Array.Empty<Placement>() : evidence)
                    .GroupBy(p => p.RecipientSlot).OrderBy(g => g.Key).Select(g => g.First()).ToArray();
                var body = kind switch
                {
                    HintKind.Empty => note.Empty,
                    HintKind.Detail => note.Detail,
                    _ => note.Overview
                };


                string template = note.Frame.Replace("{HintText}", body, StringComparison.Ordinal);
                string text = System.Text.RegularExpressions.Regex.Replace(template,
                    @"\{(CurrentPlayer|RegionName|PlayerNames|SearchInstruction)\}", match => match.Value switch
                    {
                        "{CurrentPlayer}" => currentPlayer,
                        "{RegionName}" => RegionNames[region],
                        "{PlayerNames}" => FormatNames(recipients.Select(p =>
                            p.RecipientSlot == slot ? "you" : p.RecipientName).ToArray()),
                        _ => instructionText
                    });
                result.Add(new Hint(note.Id, region, kind, detail,
                    recipients.Select(p => p.RecipientSlot).ToArray(),
                    evidence.Select(p => p.LocationId).ToArray(), text));
            }
            return result.OrderBy(h => h.NoteId).ToArray();
        }

        private static string FormatNames(string[] names) => names.Length switch
        {
            0 => "",
            1 => names[0],
            2 => names[0] + " and " + names[1],
            _ => string.Join(", ", names[..^1]) + " and " + names[^1]
        };


        // SHA-256 counter stream avoids string.GetHashCode and runtime-dependent Random sequences.
        private sealed class StableRandom(string seed, int slot, int noteId)
        {
            private long counter;
            public int Next(int count)
            {
                ulong range = 1UL << 32;
                ulong limit = range - range % (uint)count;
                uint value;
                do
                {
                    byte[] input = JsonSerializer.SerializeToUtf8Bytes(new { seed, slot, noteId, App.AppVersion, counter = counter++ });
                    value = System.Buffers.Binary.BinaryPrimitives.ReadUInt32LittleEndian(SHA256.HashData(input));
                } while (value >= limit);
                return (int)(value % (uint)count);
            }
        }

    }
}
