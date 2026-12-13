using System.Globalization;

namespace AliceHub.Core;

public readonly record struct AppearancePalette(
    uint Background, uint Surface, uint Variant, uint Primary, uint OnPrimary, uint Chip, uint ChipText)
{
    public static bool TryParseColor(string? input, out uint rgb)
    {
        string hex = (input ?? "").Trim();
        if (hex.StartsWith('#'))
            hex = hex[1..];
        if (hex.Length == 3)
            hex = string.Concat(hex.Select(c => new string(c, 2)));
        rgb = 0;
        return hex.Length == 6 && uint.TryParse(hex, NumberStyles.AllowHexSpecifier,
            CultureInfo.InvariantCulture, out rgb);
    }

    public static AppearancePalette Resolve(string? preset, string? custom, bool dark)
    {
        uint? seed = preset switch
        {
            "rose" => 0xCB5177,
            "jade" => 0x008C71,
            "amber" => 0xB77612,
            "custom" when TryParseColor(custom, out uint rgb) => rgb,
            _ => null,
        };
        if (seed is not uint color)
            return dark
                ? new(0x0E1014, 0x181B21, 0x242832, 0xA9B6FF, 0x0F1A5C, 0x2B3568, 0xC3CCFF)
                : new(0xF3F4F8, 0xFFFFFF, 0xECEEF5, 0x3F51B5, 0xFFFFFF, 0xE4E7F8, 0x2F3FA6);

        return dark
            ? new(Blend(0x0E1014, color, 7), Blend(0x181B21, color, 9),
                Blend(0x242832, color, 12), Blend(0xFFFFFF, color, 40), 0x101218,
                Blend(0x181B21, color, 24), Blend(0xFFFFFF, color, 25))
            : new(Blend(0xF3F4F8, color, 7), Blend(0xFFFFFF, color, 2),
                Blend(0xECEEF5, color, 8), Blend(0, color, 45), 0xFFFFFF,
                Blend(0xFFFFFF, color, 17), Blend(0, color, 45));
    }

    private static uint Blend(uint background, uint seed, uint percent)
    {
        uint Channel(int shift) =>
            (((background >> shift) & 255) * (100 - percent) + ((seed >> shift) & 255) * percent) / 100;
        return Channel(16) << 16 | Channel(8) << 8 | Channel(0);
    }
}
