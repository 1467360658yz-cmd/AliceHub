using System.Globalization;
using System.Text.Json.Serialization;

namespace AliceHub.Core;

public sealed class AudioMixerConfig
{
    public const string EnvAudioMixer = "ALICEHUB_AUDIO_MIXER";

    public int Master { get; set; } = AudioMixerState.DefaultVolume;
    public int Bgm { get; set; } = AudioMixerState.DefaultVolume;
    public int Se { get; set; } = AudioMixerState.DefaultVolume;
    public int Voice { get; set; } = AudioMixerState.DefaultVolume;
    public int MuteMask { get; set; }

    [JsonIgnore]
    public bool IsDefault =>
        Master == AudioMixerState.DefaultVolume &&
        Bgm == AudioMixerState.DefaultVolume &&
        Se == AudioMixerState.DefaultVolume &&
        Voice == AudioMixerState.DefaultVolume &&
        MuteMask == 0;

    public AudioMixerConfig()
    {
    }

    public AudioMixerConfig(int master, int bgm, int se, int voice, int muteMask)
    {
        Master = master;
        Bgm = bgm;
        Se = se;
        Voice = voice;
        MuteMask = muteMask;
        Normalize();
    }

    public void Normalize()
    {
        Master = Math.Clamp(Master, 0, AudioMixerState.MasterMax);
        Bgm = Math.Clamp(Bgm, 0, AudioMixerState.ChannelMax);
        Se = Math.Clamp(Se, 0, AudioMixerState.ChannelMax);
        Voice = Math.Clamp(Voice, 0, AudioMixerState.ChannelMax);
        MuteMask &= AudioMixerState.MuteAllMask;
    }

    public AudioMixerConfig NormalizedCopy() => new(Master, Bgm, Se, Voice, MuteMask);

    public string? ToEnvironmentValue()
    {
        AudioMixerConfig n = NormalizedCopy();
        if (n.IsDefault)
            return null;
        return string.Create(
            CultureInfo.InvariantCulture,
            $"{n.Master},{n.Bgm},{n.Se},{n.Voice},{n.MuteMask}");
    }
}

public static class GameAudioMixerSettings
{
    public static bool IsSupported(GameEngine engine) =>
        engine is GameEngine.System4 or GameEngine.System35;

    public static AudioMixerConfig Read(AppSettings settings, GameEntry game, string dataRoot)
    {
        if (!IsSupported(game.Engine))
            return new AudioMixerConfig();
        string key = GamePreferenceKey.Get(game, dataRoot);
        if (settings.PerGameAudioMixers.TryGetValue(key, out AudioMixerConfig? saved) && saved is not null)
            return saved.NormalizedCopy();
        return new AudioMixerConfig();
    }

    public static void Set(AppSettings settings, GameEntry game, string dataRoot, AudioMixerConfig config)
    {
        if (!IsSupported(game.Engine))
            return;

        string key = GamePreferenceKey.Get(game, dataRoot);
        AudioMixerConfig normalized = config.NormalizedCopy();
        if (normalized.IsDefault)
            settings.PerGameAudioMixers.Remove(key);
        else
            settings.PerGameAudioMixers[key] = normalized;
    }

    public static void Set(
        AppSettings settings,
        GameEntry game,
        string dataRoot,
        int master,
        int bgm,
        int se,
        int voice,
        int muteMask) =>
        Set(settings, game, dataRoot, new AudioMixerConfig(master, bgm, se, voice, muteMask));

    public static string? BuildEnvironmentValue(AppSettings settings, GameEntry game, string dataRoot) =>
        IsSupported(game.Engine) ? Read(settings, game, dataRoot).ToEnvironmentValue() : null;
}
