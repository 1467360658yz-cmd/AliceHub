using System.Globalization;

namespace AliceHub.Core;

public static class Strings
{
    public static string ResolveLanguage(string? setting)
    {
        if (setting is "zh" or "en" or "ja")
            return setting;
        string name = CultureInfo.CurrentUICulture.TwoLetterISOLanguageName.ToLowerInvariant();
        return name switch
        {
            "zh" => "zh",
            "ja" => "ja",
            _ => "en",
        };
    }

    public static string T(string lang, string zh, string en, string? ja = null) => lang switch
    {
        "zh" => zh,
        "ja" => ja ?? en,
        _ => en,
    };
}
