using System;
using System.Collections.Generic;
using System.Text;

namespace SekiroAPClient.Classes
{
    public class NpcShopItemsResolver
    {
        public static long[] GetNpcShopItems(uint npcShopId, bool isShopFull = true)
        {
            if (!MerchantLotIds.TryGetValue(npcShopId, out ShopLotIds? shop))
                return [];

            if (!isShopFull || shop.FullShopLotIds is not { Length: > 0 })
                return shop.RegularLotIds;

            return [.. shop.RegularLotIds, .. shop.FullShopLotIds ];
        }

        public record ShopLotIds(long[] RegularLotIds, long[]? FullShopLotIds = null);

        private static readonly IReadOnlyDictionary<uint, ShopLotIds>
            MerchantLotIds = new Dictionary<uint, ShopLotIds>
            {
                [110470] = new(
                    RegularLotIds:
                    [
                        1100400, // Gourd Seed
                        1100450, // Gourd Seed, discounted

                        1100406, // Sabimaru Memo
                        1100456, // Sabimaru Memo, discounted

                        1100408, // Three-story Pagoda Memo
                        1100458, // Three-story Pagoda Memo, discounted
                    ],
                    FullShopLotIds:
                    [
                        1100407, // Valley Apparitions Memo
                        1100457, // Valley Apparitions Memo, discounted
                    ]), // Fujioka the Info Broker

                [100360] = new(
                    RegularLotIds:
                    [
                        1000000, // Floating Passage Text
                        1000001, // Withered Red Gourd
                        1000002, // Mask Fragment: Right
                        1000003, // Divine Grass

                        // Available after using Koremori's Truly Precious Bait
                        //1000005, // Mask Fragment: Left
                        //1000007, // Dragon's Blood Droplet
                    ]), // Pot Noble Harunaga

                [110410] = new(
                    RegularLotIds:
                    [
                        1100000, // Robert's Firecrackers
                        1100050, // Robert's Firecrackers, discounted
                    ]), // Crow's Bed Memorial Mob

                [110171] = new(
                    RegularLotIds:
                    [
                        1100200, // Phantom Kunai
                        1100250, // Phantom Kunai, discounted                       
                    ]), // Anayama the Peddler

                [110420] = new(
                    RegularLotIds:
                    [
                        1100100, // Robert's Firecrackers
                        1100150, // Robert's Firecrackers, discounted

                        1100101, // Gourd Seed
                        1100151, // Gourd Seed, discounted
                    ]), // Battlefield Memorial Mob

                [111430] = new(
                    RegularLotIds:
                    [
                        1110000, // Prayer Bead
                        1110050, // Prayer Bead, discounted

                        1110001, // Mask Fragment: Dragon
                        1110051, // Mask Fragment: Dragon, discounted
                    ]), // Dungeon Memorial Mob

                [111140] = new(
                    RegularLotIds:
                    [
                        1111400, // Iron Fortress
                        1111450, // Iron Fortress, discounted

                        1111401, // Anti-air Deathblow Text
                        1111451, // Anti-air Deathblow Text, discounted
                    ]), // Blackhat Badger

                [200450] = new(
                    RegularLotIds:
                    [
                        2000000, // Five-color Rice
                        2000050, // Five-color Rice, discounted
                    ]), // Shugendo Memorial Mob

                [170440] = new(
                    RegularLotIds:
                    [
                        1700000, // Green Mossy Gourd
                        1700050, // Green Mossy Gourd, discounted
                    ]), // Toxic Memorial Mob

                [150460] = new(
                    RegularLotIds:
                    [
                        1500000, // Mottled Purple Gourd
                        1500050, // Mottled Purple Gourd, discounted

                        1500007, // Dragonspring Sake
                        1500057, // Dragonspring Sake, discounted
                    ]), // Exiled Memorial Mob

                [250360] = new(
                    RegularLotIds:
                    [
                        2500000, // Mask Fragment: Left
                        2500002, // Dragon's Blood Droplet

                        // Available after using Harunaga's Truly Precious Bait
                        //2500004, // Floating Passage Text
                        //2500005, // Withered Red Gourd
                        //2500006, // Mask Fragment: Right
                        //2500007, // Divine Grass
                    ]), // Pot Noble Koremori
            };
    }

}
