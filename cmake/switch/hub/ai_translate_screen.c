#include "ai_translate.h"
#include "platform.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

enum {
    AI_ROW_ENABLE = 0,
    AI_ROW_MODE,
    AI_ROW_PRESET,
    AI_ROW_URL,
    AI_ROW_KEY,
    AI_ROW_MODEL,
    AI_ROW_LANG,
    AI_ROW_TEMP,
    AI_ROW_TEST,
    AI_ROW_CLEAR_CACHE,
    AI_ROW_COUNT
};

static const char *const kTargetLangs[] = {"zh-CN", "zh-TW", "en", "ko"};
static HubAiTranslateConfig ui_cfg;
static bool ui_loaded;
static char ui_temp_buf[16];
static char ui_key_buf[32];
static char ui_test_status[160];

static pthread_t test_thread;
static bool test_running;
static atomic_bool test_done;
static bool test_ok;
static char test_result[160];
static HubAiTranslateConfig test_cfg_copy;

static void ensure_loaded(void)
{
    if (!ui_loaded) {
        (void)hub_ai_config_load(hub_root(), &ui_cfg);
        ui_loaded = true;
    }
}

static void save_cfg(HubApp *app)
{
    if (!hub_ai_config_save(hub_root(), &ui_cfg)) {
        hub_dialog(app,
                   hub_tr("无法保存翻译设置", "翻訳設定を保存できません", "Could not save AI translation settings"),
                   hub_tr("请检查存储目录是否可写。", "ストレージが書き込み可能か確認してください。", "Check that storage is writable."));
    }
}

static void *test_worker(void *unused)
{
    (void)unused;
    char out[256] = {0};
    char err[160] = {0};
    test_ok = hub_ai_translate_sync(&test_cfg_copy, "\xe3\x81\x8a\xe3\x81\xaf\xe3\x82\x88\xe3\x81\x86\xe3\x81\x94\xe3\x81\x96\xe3\x81\x84\xe3\x81\xbe\xe3\x81\x99\xe3\x80\x82",
                                    out, sizeof(out), err);
    snprintf(test_result, sizeof(test_result), "%s", test_ok ? out : (err[0] ? err : "Failed"));
    atomic_store(&test_done, true);
    hub_notify_redraw();
    return NULL;
}

static void poll_test_worker(HubApp *app)
{
    if (test_running && atomic_load(&test_done)) {
        pthread_join(test_thread, NULL);
        test_running = false;
        snprintf(ui_test_status, sizeof(ui_test_status), "%s", test_result);
        hub_toast(app, test_ok
            ? hub_tr("翻译连接测试成功", "翻訳接続テスト成功", "Translation connection OK")
            : hub_tr("翻译连接测试失败", "翻訳接続テスト失敗", "Translation connection failed"));
    }
}

static HubItem item(const void *unused, size_t index)
{
    (void)unused;
    ensure_loaded();
    switch (index) {
    case AI_ROW_ENABLE:
        return (HubItem){
            hub_tr("启用 AI 实时翻译", "AI リアルタイム翻訳を有効化", "Enable AI Live Translation"),
            ui_cfg.enabled ? hub_tr("开启", "オン", "On") : hub_tr("关闭", "オフ", "Off")
        };
    case AI_ROW_MODE:
        return (HubItem){
            hub_tr("翻译模式", "翻訳モード", "Translation Mode"),
            ui_cfg.mode == HUB_AI_MODE_INJECT
                ? hub_tr("注入替换", "注入置換", "Inject Replace")
                : hub_tr("悬浮字幕", "オーバーレイ字幕", "Floating Subtitles")
        };
    case AI_ROW_PRESET: {
        const HubAiProviderPreset *p = hub_ai_find_preset(ui_cfg.provider_id);
        return (HubItem){
            hub_tr("服务商预设", "プロバイダープリセット", "Provider Preset"),
            p ? p->label : ui_cfg.provider_id
        };
    }
    case AI_ROW_URL:
        return (HubItem){
            hub_tr("API 地址", "API エンドポイント", "API Endpoint"),
            ui_cfg.api_url[0] ? ui_cfg.api_url : hub_tr("未设置", "未設定", "Not set")
        };
    case AI_ROW_KEY:
        snprintf(ui_key_buf, sizeof(ui_key_buf), "%s",
                 ui_cfg.api_key[0] ? "********" : hub_tr("未设置", "未設定", "Not set"));
        return (HubItem){hub_tr("API 密钥", "API キー", "API Key"), ui_key_buf};
    case AI_ROW_MODEL:
        return (HubItem){
            hub_tr("模型名称", "モデル名", "Model Name"),
            ui_cfg.model[0] ? ui_cfg.model : hub_tr("未设置", "未設定", "Not set")
        };
    case AI_ROW_LANG:
        return (HubItem){hub_tr("目标语言", "翻訳先言語", "Target Language"), ui_cfg.target_lang};
    case AI_ROW_TEMP:
        snprintf(ui_temp_buf, sizeof(ui_temp_buf), "%.2f", (double)ui_cfg.temperature_pct / 100.0);
        return (HubItem){hub_tr("采样温度", "温度", "Temperature"), ui_temp_buf};
    case AI_ROW_TEST:
        return (HubItem){
            hub_tr("测试翻译连接", "翻訳接続テスト", "Test Translation Connection"),
            test_running
                ? hub_tr("测试中…", "テスト中…", "Testing...")
                : (ui_test_status[0] ? ui_test_status : NULL)
        };
    default:
        return (HubItem){
            hub_tr("清空翻译缓存", "翻訳キャッシュを消去", "Clear Translation Cache"),
            NULL
        };
    }
}

static void draw(HubApp *app, size_t *focus, const HubGame *unused)
{
    (void)unused;
    ensure_loaded();
    poll_test_worker(app);
    if (*focus >= AI_ROW_COUNT)
        *focus = 0;
    hub_heading(app,
                hub_tr("AI 实时翻译", "AI リアルタイム翻訳", "AI Live Translation"),
                hub_tr("支持 System 4 / 3.5 / 1–3", "System 4 / 3.5 / 1–3 対応", "System 4 / 3.5 / 1-3"));
    hub_list(app, AI_ROW_COUNT, *focus, item, NULL);
    hub_hints_extra(app, hub_tr("修改/执行", "変更/実行", "Select"),
                    hub_tr("返回", "戻る", "Back"), NULL, NULL, true);
}

static bool input(HubApp *app, size_t *focus, const HubGame *unused, HubInput event)
{
    (void)unused;
    ensure_loaded();
    poll_test_worker(app);

    if (event == HUB_LEFT || event == HUB_RIGHT) {
        int delta = (event == HUB_LEFT) ? -1 : 1;
        if (*focus == AI_ROW_ENABLE) {
            ui_cfg.enabled = !ui_cfg.enabled;
            save_cfg(app);
            return true;
        }
        if (*focus == AI_ROW_MODE) {
            ui_cfg.mode = (ui_cfg.mode == HUB_AI_MODE_INJECT) ? HUB_AI_MODE_SUBTITLES : HUB_AI_MODE_INJECT;
            save_cfg(app);
            return true;
        }
        if (*focus == AI_ROW_PRESET) {
            size_t cnt = 0;
            const HubAiProviderPreset *ps = hub_ai_presets(&cnt);
            size_t idx = 0;
            for (size_t i = 0; i < cnt; ++i) {
                if (!strcmp(ps[i].id, ui_cfg.provider_id)) { idx = i; break; }
            }
            idx = (idx + cnt + (delta < 0 ? cnt - 1 : 1)) % cnt;
            snprintf(ui_cfg.provider_id, sizeof(ui_cfg.provider_id), "%s", ps[idx].id);
            snprintf(ui_cfg.api_url, sizeof(ui_cfg.api_url), "%s", ps[idx].endpoint);
            snprintf(ui_cfg.model, sizeof(ui_cfg.model), "%s", ps[idx].default_model);
            save_cfg(app);
            return true;
        }
        if (*focus == AI_ROW_LANG) {
            size_t cnt = sizeof(kTargetLangs) / sizeof(*kTargetLangs);
            size_t idx = 0;
            for (size_t i = 0; i < cnt; ++i) {
                if (!strcmp(kTargetLangs[i], ui_cfg.target_lang)) { idx = i; break; }
            }
            idx = (idx + cnt + (delta < 0 ? cnt - 1 : 1)) % cnt;
            snprintf(ui_cfg.target_lang, sizeof(ui_cfg.target_lang), "%s", kTargetLangs[idx]);
            save_cfg(app);
            return true;
        }
        if (*focus == AI_ROW_TEMP) {
            int next = ui_cfg.temperature_pct + delta * 10;
            if (next < 0) next = 0;
            if (next > 100) next = 100;
            ui_cfg.temperature_pct = next;
            save_cfg(app);
            return true;
        }
    }

    if (event != HUB_CONFIRM)
        return hub_move_focus(focus, AI_ROW_COUNT, 1, 5, event);

    if (*focus == AI_ROW_ENABLE) {
        ui_cfg.enabled = !ui_cfg.enabled;
        save_cfg(app);
    } else if (*focus == AI_ROW_MODE) {
        ui_cfg.mode = (ui_cfg.mode == HUB_AI_MODE_INJECT) ? HUB_AI_MODE_SUBTITLES : HUB_AI_MODE_INJECT;
        save_cfg(app);
    } else if (*focus == AI_ROW_PRESET) {
        size_t cnt = 0;
        const HubAiProviderPreset *ps = hub_ai_presets(&cnt);
        size_t idx = 0;
        for (size_t i = 0; i < cnt; ++i) {
            if (!strcmp(ps[i].id, ui_cfg.provider_id)) { idx = i; break; }
        }
        idx = (idx + 1) % cnt;
        snprintf(ui_cfg.provider_id, sizeof(ui_cfg.provider_id), "%s", ps[idx].id);
        snprintf(ui_cfg.api_url, sizeof(ui_cfg.api_url), "%s", ps[idx].endpoint);
        snprintf(ui_cfg.model, sizeof(ui_cfg.model), "%s", ps[idx].default_model);
        save_cfg(app);
    } else if (*focus == AI_ROW_URL) {
        char buf[HUB_AI_URL_SIZE] = {0};
        if (hub_text_prompt(app, hub_tr("API 地址", "API エンドポイント", "API Endpoint"),
                            "https://api.deepseek.com/v1", ui_cfg.api_url, false, buf, sizeof(buf))) {
            snprintf(ui_cfg.api_url, sizeof(ui_cfg.api_url), "%s", buf);
            save_cfg(app);
        }
    } else if (*focus == AI_ROW_KEY) {
        char buf[HUB_AI_KEY_SIZE] = {0};
        if (hub_text_prompt(app, hub_tr("API 密钥", "API キー", "API Key"),
                            "sk-...", "", false, buf, sizeof(buf))) {
            snprintf(ui_cfg.api_key, sizeof(ui_cfg.api_key), "%s", buf);
            save_cfg(app);
        }
    } else if (*focus == AI_ROW_MODEL) {
        char buf[HUB_AI_MODEL_SIZE] = {0};
        if (hub_text_prompt(app, hub_tr("模型名称", "モデル名", "Model Name"),
                            "deepseek-chat", ui_cfg.model, false, buf, sizeof(buf))) {
            snprintf(ui_cfg.model, sizeof(ui_cfg.model), "%s", buf);
            save_cfg(app);
        }
    } else if (*focus == AI_ROW_LANG) {
        size_t cnt = sizeof(kTargetLangs) / sizeof(*kTargetLangs);
        size_t idx = 0;
        for (size_t i = 0; i < cnt; ++i) {
            if (!strcmp(kTargetLangs[i], ui_cfg.target_lang)) { idx = i; break; }
        }
        snprintf(ui_cfg.target_lang, sizeof(ui_cfg.target_lang), "%s", kTargetLangs[(idx + 1) % cnt]);
        save_cfg(app);
    } else if (*focus == AI_ROW_TEMP) {
        ui_cfg.temperature_pct = (ui_cfg.temperature_pct + 10) % 110;
        save_cfg(app);
    } else if (*focus == AI_ROW_TEST) {
        if (!test_running) {
            test_cfg_copy = ui_cfg;
            atomic_store(&test_done, false);
            if (pthread_create(&test_thread, NULL, test_worker, NULL) == 0) {
                test_running = true;
            }
        }
    } else if (*focus == AI_ROW_CLEAR_CACHE) {
        hub_ai_cache_clear();
        hub_toast(app, hub_tr("已清空翻译缓存", "翻訳キャッシュを消去しました", "Translation cache cleared"));
    }
    return true;
}

static const char *setting_label(void)
{
    return hub_tr("AI 实时翻译", "AI リアルタイム翻訳", "AI Live Translation");
}

bool hub_register_ai_translate(HubApp *app)
{
    static const HubScreen screen = {"settings.ai_translate", draw, input};
    static const HubActionEntry entry = {NULL, "settings.ai_translate", NULL, setting_label};
    return hub_register_screen(app, &screen) &&
           hub_register_action(app, HUB_SETTING_ENTRY, &entry);
}
