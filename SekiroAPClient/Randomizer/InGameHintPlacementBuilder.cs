using Archipelago.MultiClient.Net.Enums;
using Archipelago.MultiClient.Net.Models;
using RandomizerCommon;
using static RandomizerCommon.LocationData;
using static SekiroAPClient.Randomizer.InGameHintGenerator;

namespace SekiroAPClient.Randomizer;

public static class InGameHintPlacementBuilder
{
    public static List<Placement> PreparePlacements(
        IEnumerable<ScoutedItemInfo> locations,
        IReadOnlyDictionary<long, SlotKey> locationToSlot,
        LocationData data,
        AnnotationData annotations)
    {
        var result = new List<Placement>();
        foreach (var info in locations)
        {
            int separator = info.LocationName.IndexOf(": ", StringComparison.Ordinal);
            if (separator <= 0)
                throw new InvalidOperationException($"[Hints] Invalid location name: {info.LocationId} ({info.LocationName}).");

            if (!locationToSlot.TryGetValue(info.LocationId, out var target))
                  throw new InvalidOperationException($"[Hints] No game location for {info.LocationId} ({info.LocationName}).");

            var location = data.Location(target);
            var traits = GetTraits(location, annotations);
            result.Add(new Placement(info.LocationId,
                NormalizeRegion(info.LocationName[..separator]),
                info.Player.Slot, info.Player.Name,
                (info.Flags & ItemFlags.Advancement) != 0, traits));
        }
        return result;
    }

    private static LocationTraits GetTraits(ItemLocation location, AnnotationData annotations)
    {
        if (!annotations.Slots.TryGetValue(location.LocScope, out var slot))
            return LocationTraits.None;
        if (slot.HasTag("boss"))
            return LocationTraits.BossReward;
        // bosshint also marks pickups beyond a boss, not necessarily boss drops.
        if (slot.HasTag("bosshint"))
            return LocationTraits.None;
        if (slot.HasTag("miniboss"))
            return LocationTraits.MinibossReward;
        if (slot.HasTag("enemyhint") || slot.HasTag("carp"))
            return LocationTraits.None;
        if (location.Keys.Any(k => k.Type == LocationKey.LocationType.SHOP && k.ID / 100 != 11005))
            return LocationTraits.Shop;

        var traits = LocationTraits.None;
        if (slot.Area?.EndsWith("_underwater", StringComparison.Ordinal) == true || slot.HasTag("underwater"))
            traits |= LocationTraits.Underwater;
        if (location.Keys.Any(k => k.Type == LocationKey.LocationType.LOT &&
            k.Entities.Any(e => e.ModelName is "o005300" or "o005400" or "o255300")))
            traits |= LocationTraits.Chest;

        return traits;
    }
}
