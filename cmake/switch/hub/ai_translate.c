#include "ai_translate.h"
#include "cJSON.h"
#include "platform.h"

#include <ctype.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifdef ALICEHUB_HAS_CURL
#include <curl/curl.h>
#endif

static const HubAiProviderPreset kPresets[HUB_AI_PRESET_COUNT] = {
    {"deepseek", "DeepSeek", "https://api.deepseek.com/v1", "deepseek-chat", true, false},
    {"gemini", "Gemini", "https://generativelanguage.googleapis.com/v1beta/openai", "gemini-2.5-flash", true, false},
    {"openai", "OpenAI", "https://api.openai.com/v1", "gpt-4o-mini", true, false},
    {"claude", "Claude", "https://api.anthropic.com/v1", "claude-3-5-haiku-latest", true, true},
    {"qwen", "Qwen", "https://dashscope.aliyuncs.com/compatible-mode/v1", "qwen-turbo", true, false},
    {"zhipu", "Zhipu GLM", "https://open.bigmodel.cn/api/paas/v4", "glm-4-flash", true, false},
    {"kimi", "Kimi", "https://api.moonshot.cn/v1", "moonshot-v1-8k", true, false},
    {"doubao", "Volcengine Ark", "https://ark.cn-beijing.volces.com/api/v3", "doubao-1-5-lite-32k", true, false},
    {"minimax", "MiniMax", "https://api.minimaxi.com/v1", "MiniMax-Text-01", true, false},
    {"siliconflow", "SiliconFlow", "https://api.siliconflow.cn/v1", "Qwen/Qwen2.5-7B-Instruct", true, false},
    {"openrouter", "OpenRouter", "https://openrouter.ai/api/v1", "google/gemini-2.5-flash", true, false},
    {"groq", "Groq", "https://api.groq.com/openai/v1", "llama-3.3-70b-versatile", true, false},
    {"xai", "xAI Grok", "https://api.x.ai/v1", "grok-2-latest", true, false},
    {"sakura", "SakuraLLM", "http://127.0.0.1:8080/v1", "sakura", false, false},
    {"ollama", "Ollama", "http://127.0.0.1:11434/v1", "qwen2.5:7b", false, false},
};

const HubAiProviderPreset *hub_ai_presets(size_t *count_out)
{
    if (count_out)
        *count_out = HUB_AI_PRESET_COUNT;
    return kPresets;
}

const HubAiProviderPreset *hub_ai_find_preset(const char *id)
{
    if (!id || !*id)
        return NULL;
    for (size_t i = 0; i < HUB_AI_PRESET_COUNT; ++i) {
        if (!strcasecmp(kPresets[i].id, id))
            return &kPresets[i];
    }
    return NULL;
}

void hub_ai_config_defaults(HubAiTranslateConfig *cfg)
{
    if (!cfg)
        return;
    memset(cfg, 0, sizeof(*cfg));
    cfg->enabled = false;
    snprintf(cfg->provider_id, sizeof(cfg->provider_id), "%s", kPresets[0].id);
    snprintf(cfg->api_url, sizeof(cfg->api_url), "%s", kPresets[0].endpoint);
    snprintf(cfg->model, sizeof(cfg->model), "%s", kPresets[0].default_model);
    snprintf(cfg->target_lang, sizeof(cfg->target_lang), "%s", "zh-CN");
    cfg->mode = HUB_AI_MODE_SUBTITLES;
    cfg->temperature_pct = 20;
    cfg->transparent_subtitles = false;
}

static void trim_inplace(char *s)
{
    if (!s)
        return;
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1]))
        s[--len] = '\0';
    size_t start = 0;
    while (s[start] && isspace((unsigned char)s[start]))
        ++start;
    if (start > 0)
        memmove(s, s + start, len - start + 1);
}

void hub_ai_config_normalize(HubAiTranslateConfig *cfg)
{
    if (!cfg)
        return;
    trim_inplace(cfg->provider_id);
    trim_inplace(cfg->api_url);
    trim_inplace(cfg->api_key);
    trim_inplace(cfg->model);
    trim_inplace(cfg->target_lang);
    if (!cfg->provider_id[0])
        snprintf(cfg->provider_id, sizeof(cfg->provider_id), "%s", kPresets[0].id);
    if (!cfg->target_lang[0])
        snprintf(cfg->target_lang, sizeof(cfg->target_lang), "%s", "zh-CN");
    if (cfg->mode != HUB_AI_MODE_INJECT)
        cfg->mode = HUB_AI_MODE_SUBTITLES;
    if (cfg->temperature_pct < 0)
        cfg->temperature_pct = 0;
    if (cfg->temperature_pct > 100)
        cfg->temperature_pct = 100;
}

static bool config_path(const char *root, char out[HUB_PATH_SIZE])
{
    if (!root || !*root)
        return false;
    int n = snprintf(out, HUB_PATH_SIZE, "%s/ai_translate.json", root);
    return n > 0 && n < HUB_PATH_SIZE;
}

bool hub_ai_config_load(const char *root, HubAiTranslateConfig *cfg)
{
    if (!cfg)
        return false;
    hub_ai_config_defaults(cfg);
    char path[HUB_PATH_SIZE];
    if (!config_path(root, path))
        return false;
    FILE *fp = fopen(path, "rb");
    if (!fp)
        return false;
    char buf[4096];
    size_t len = fread(buf, 1, sizeof(buf) - 1, fp);
    fclose(fp);
    buf[len] = '\0';
    cJSON *j = cJSON_Parse(buf);
    if (!j || !cJSON_IsObject(j)) {
        cJSON_Delete(j);
        return false;
    }
    const cJSON *v;
    if ((v = cJSON_GetObjectItemCaseSensitive(j, "enabled")) && cJSON_IsBool(v))
        cfg->enabled = cJSON_IsTrue(v);
    if ((v = cJSON_GetObjectItemCaseSensitive(j, "providerId")) && cJSON_IsString(v) && v->valuestring)
        snprintf(cfg->provider_id, sizeof(cfg->provider_id), "%s", v->valuestring);
    if ((v = cJSON_GetObjectItemCaseSensitive(j, "apiUrl")) && cJSON_IsString(v) && v->valuestring)
        snprintf(cfg->api_url, sizeof(cfg->api_url), "%s", v->valuestring);
    if ((v = cJSON_GetObjectItemCaseSensitive(j, "apiKey")) && cJSON_IsString(v) && v->valuestring)
        snprintf(cfg->api_key, sizeof(cfg->api_key), "%s", v->valuestring);
    if ((v = cJSON_GetObjectItemCaseSensitive(j, "model")) && cJSON_IsString(v) && v->valuestring)
        snprintf(cfg->model, sizeof(cfg->model), "%s", v->valuestring);
    if ((v = cJSON_GetObjectItemCaseSensitive(j, "targetLang")) && cJSON_IsString(v) && v->valuestring)
        snprintf(cfg->target_lang, sizeof(cfg->target_lang), "%s", v->valuestring);
    if ((v = cJSON_GetObjectItemCaseSensitive(j, "mode")) && cJSON_IsString(v) && v->valuestring)
        cfg->mode = !strcmp(v->valuestring, "inject") ? HUB_AI_MODE_INJECT : HUB_AI_MODE_SUBTITLES;
    if ((v = cJSON_GetObjectItemCaseSensitive(j, "temperaturePct")) && cJSON_IsNumber(v))
        cfg->temperature_pct = v->valueint;
    if ((v = cJSON_GetObjectItemCaseSensitive(j, "transparentSubtitles")) && cJSON_IsBool(v))
        cfg->transparent_subtitles = cJSON_IsTrue(v);
    cJSON_Delete(j);
    hub_ai_config_normalize(cfg);
    return true;
}

bool hub_ai_config_save(const char *root, const HubAiTranslateConfig *cfg)
{
    if (!root || !*root || !cfg)
        return false;
    HubAiTranslateConfig norm = *cfg;
    hub_ai_config_normalize(&norm);
    char path[HUB_PATH_SIZE], tmp[HUB_PATH_SIZE];
    if (!config_path(root, path))
        return false;
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int)sizeof(tmp))
        return false;

    cJSON *j = cJSON_CreateObject();
    if (!j)
        return false;
    cJSON_AddBoolToObject(j, "enabled", norm.enabled);
    cJSON_AddStringToObject(j, "providerId", norm.provider_id);
    cJSON_AddStringToObject(j, "apiUrl", norm.api_url);
    cJSON_AddStringToObject(j, "apiKey", norm.api_key);
    cJSON_AddStringToObject(j, "model", norm.model);
    cJSON_AddStringToObject(j, "targetLang", norm.target_lang);
    cJSON_AddStringToObject(j, "mode", norm.mode == HUB_AI_MODE_INJECT ? "inject" : "subtitles");
    cJSON_AddNumberToObject(j, "temperaturePct", norm.temperature_pct);
    cJSON_AddBoolToObject(j, "transparentSubtitles", norm.transparent_subtitles);
    char *printed = cJSON_PrintUnformatted(j);
    cJSON_Delete(j);
    if (!printed)
        return false;

    FILE *fp = fopen(tmp, "wb");
    if (!fp) {
        free(printed);
        return false;
    }
    size_t plen = strlen(printed);
    bool ok = fwrite(printed, 1, plen, fp) == plen && fputc('\n', fp) != EOF;
    if (fclose(fp) != 0)
        ok = false;
    free(printed);
    if (!ok) {
        remove(tmp);
        return false;
    }
    if (rename(tmp, path) != 0) {
        /* Switch fsdev, PS Vita ux0:, and Windows do not overwrite an existing
         * destination via rename(). Swap safely through a backup path so a
         * failed replace never discards the previous config. */
        char bak[HUB_PATH_SIZE + 16];
        int bn = snprintf(bak, sizeof(bak), "%s.bak", path);
        bool had_bak = false;
        if (bn > 0 && (size_t)bn < sizeof(bak)) {
            remove(bak);
            had_bak = (rename(path, bak) == 0);
        }
        if (rename(tmp, path) != 0) {
            if (had_bak)
                rename(bak, path);
            remove(tmp);
            return false;
        }
        if (had_bak)
            remove(bak);
    }
    return true;
}

static bool is_anthropic_cfg(const HubAiTranslateConfig *cfg)
{
    if (!cfg)
        return false;
    if (!strcasecmp(cfg->provider_id, "claude"))
        return true;
    const char *p = cfg->api_url;
    for (; *p; ++p) {
        if (!strncasecmp(p, "anthropic.com", 13))
            return true;
    }
    return false;
}

static bool has_suffix_ci(const char *s, const char *suffix)
{
    size_t a = strlen(s), b = strlen(suffix);
    return a >= b && !strcasecmp(s + a - b, suffix);
}

bool hub_ai_resolve_endpoint(const HubAiTranslateConfig *cfg, char out[HUB_AI_URL_SIZE + 32])
{
    if (!cfg || !out)
        return false;
    char base[HUB_AI_URL_SIZE];
    snprintf(base, sizeof(base), "%s", cfg->api_url);
    trim_inplace(base);
    size_t len = strlen(base);
    while (len > 0 && base[len - 1] == '/')
        base[--len] = '\0';
    if (len == 0)
        return false;
    if (is_anthropic_cfg(cfg)) {
        if (has_suffix_ci(base, "/messages"))
            snprintf(out, HUB_AI_URL_SIZE + 32, "%s", base);
        else if (has_suffix_ci(base, "/v1"))
            snprintf(out, HUB_AI_URL_SIZE + 32, "%s/messages", base);
        else
            snprintf(out, HUB_AI_URL_SIZE + 32, "%s/v1/messages", base);
    } else {
        if (has_suffix_ci(base, "/chat/completions"))
            snprintf(out, HUB_AI_URL_SIZE + 32, "%s", base);
        else
            snprintf(out, HUB_AI_URL_SIZE + 32, "%s/chat/completions", base);
    }
    return true;
}

void hub_ai_strip_think_tags(const char *in, char *out, size_t out_cap)
{
    if (!out || out_cap == 0)
        return;
    out[0] = '\0';
    if (!in || !*in)
        return;
    size_t w = 0;
    const char *p = in;
    while (*p && w + 1 < out_cap) {
        if (!strncasecmp(p, "<think>", 7)) {
            const char *end = p + 7;
            while (*end && strncasecmp(end, "</think>", 8) != 0)
                ++end;
            if (*end) {
                p = end + 8;
                continue;
            }
            break;
        }
        out[w++] = *p++;
    }
    out[w] = '\0';
    trim_inplace(out);
}

#define AI_CACHE_CAP 128

typedef struct {
    char *key;
    char *val;
    uint64_t seq;
} AiCacheSlot;

static pthread_mutex_t g_cache_mu = PTHREAD_MUTEX_INITIALIZER;
static AiCacheSlot g_cache[AI_CACHE_CAP];
static uint64_t g_cache_seq = 0;

void hub_ai_cache_clear(void)
{
    pthread_mutex_lock(&g_cache_mu);
    for (size_t i = 0; i < AI_CACHE_CAP; ++i) {
        free(g_cache[i].key);
        free(g_cache[i].val);
        g_cache[i].key = NULL;
        g_cache[i].val = NULL;
        g_cache[i].seq = 0;
    }
    pthread_mutex_unlock(&g_cache_mu);
}

static bool cache_lookup(const char *key, char *out, size_t out_cap)
{
    bool hit = false;
    pthread_mutex_lock(&g_cache_mu);
    for (size_t i = 0; i < AI_CACHE_CAP; ++i) {
        if (g_cache[i].key && !strcmp(g_cache[i].key, key)) {
            g_cache[i].seq = ++g_cache_seq;
            snprintf(out, out_cap, "%s", g_cache[i].val ? g_cache[i].val : "");
            hit = true;
            break;
        }
    }
    pthread_mutex_unlock(&g_cache_mu);
    return hit;
}

#ifdef ALICEHUB_HAS_CURL
static void cache_store(const char *key, const char *val)
{
    if (!key || !*key || !val || !*val)
        return;
    pthread_mutex_lock(&g_cache_mu);
    size_t victim = 0;
    uint64_t oldest = UINT64_MAX;
    for (size_t i = 0; i < AI_CACHE_CAP; ++i) {
        if (g_cache[i].key && !strcmp(g_cache[i].key, key)) {
            victim = i;
            break;
        }
        if (!g_cache[i].key) {
            victim = i;
            break;
        }
        if (g_cache[i].seq < oldest) {
            oldest = g_cache[i].seq;
            victim = i;
        }
    }
    free(g_cache[victim].key);
    free(g_cache[victim].val);
    g_cache[victim].key = strdup(key);
    g_cache[victim].val = strdup(val);
    g_cache[victim].seq = ++g_cache_seq;
    pthread_mutex_unlock(&g_cache_mu);
}

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} CurlBuf;

static size_t curl_write_cb(void *ptr, size_t size, size_t nmemb, void *userdata)
{
    CurlBuf *b = (CurlBuf *)userdata;
    size_t total = size * nmemb;
    if (total == 0)
        return 0;
    if (b->len + total + 1 > 262144u)
        return 0;
    if (b->len + total + 1 > b->cap) {
        size_t next = b->cap ? b->cap * 2u : 4096u;
        while (next < b->len + total + 1)
            next *= 2u;
        char *grown = realloc(b->data, next);
        if (!grown)
            return 0;
        b->data = grown;
        b->cap = next;
    }
    memcpy(b->data + b->len, ptr, total);
    b->len += total;
    b->data[b->len] = '\0';
    return total;
}
#endif

bool hub_ai_translate_sync(const HubAiTranslateConfig *cfg, const char *source_utf8,
                           char *out_utf8, size_t out_cap, char error[160])
{
    if (out_utf8 && out_cap > 0)
        out_utf8[0] = '\0';
    if (error)
        error[0] = '\0';
    if (!cfg || !source_utf8 || !*source_utf8 || !out_utf8 || out_cap < 2) {
        if (error) snprintf(error, 160, "Invalid translation arguments.");
        return false;
    }

    char ckey[1024];
    snprintf(ckey, sizeof(ckey), "%s|%s|%s", cfg->target_lang, cfg->model, source_utf8);
    if (cache_lookup(ckey, out_utf8, out_cap))
        return true;

    char url[HUB_AI_URL_SIZE + 32];
    if (!hub_ai_resolve_endpoint(cfg, url)) {
        if (error) snprintf(error, 160, "Invalid API endpoint URL.");
        return false;
    }

#ifndef ALICEHUB_HAS_CURL
    if (error) snprintf(error, 160, "HTTP client unavailable in standalone build.");
    return false;
#else
    bool anthropic = is_anthropic_cfg(cfg);
    cJSON *body = cJSON_CreateObject();
    if (!body)
        return false;
    cJSON_AddStringToObject(body, "model", cfg->model);
    cJSON_AddNumberToObject(body, "max_tokens", 512);
    cJSON_AddNumberToObject(body, "temperature", (double)cfg->temperature_pct / 100.0);
    char sys_prompt[256];
    snprintf(sys_prompt, sizeof(sys_prompt),
             "You are a visual novel translator. Translate the Japanese game line into natural %s. Output ONLY the translation.",
             cfg->target_lang);
    cJSON *messages = cJSON_AddArrayToObject(body, "messages");
    if (anthropic) {
        cJSON_AddStringToObject(body, "system", sys_prompt);
    } else {
        cJSON *sm = cJSON_CreateObject();
        cJSON_AddStringToObject(sm, "role", "system");
        cJSON_AddStringToObject(sm, "content", sys_prompt);
        cJSON_AddItemToArray(messages, sm);
    }
    cJSON *um = cJSON_CreateObject();
    cJSON_AddStringToObject(um, "role", "user");
    cJSON_AddStringToObject(um, "content", source_utf8);
    cJSON_AddItemToArray(messages, um);
    char *payload = cJSON_PrintUnformatted(body);
    cJSON_Delete(body);
    if (!payload)
        return false;

    CURL *curl = curl_easy_init();
    if (!curl) {
        free(payload);
        if (error) snprintf(error, 160, "Failed to initialize HTTP client.");
        return false;
    }
    struct curl_slist *headers = NULL;
    headers = curl_slist_append(headers, "Content-Type: application/json");
    if (anthropic) {
        headers = curl_slist_append(headers, "anthropic-version: 2023-06-01");
        if (cfg->api_key[0]) {
            char kh[HUB_AI_KEY_SIZE + 32];
            snprintf(kh, sizeof(kh), "x-api-key: %s", cfg->api_key);
            headers = curl_slist_append(headers, kh);
        }
    } else if (cfg->api_key[0]) {
        char ah[HUB_AI_KEY_SIZE + 32];
        snprintf(ah, sizeof(ah), "Authorization: Bearer %s", cfg->api_key);
        headers = curl_slist_append(headers, ah);
    }

    CurlBuf resp = {0};
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, payload);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    hub_curl_apply_ca(curl);

    CURLcode rc = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    free(payload);

    if (rc != CURLE_OK) {
        if (error) snprintf(error, 160, "Network error: %s", curl_easy_strerror(rc));
        free(resp.data);
        return false;
    }
    if (http_code < 200 || http_code >= 300 || !resp.data) {
        if (error) snprintf(error, 160, "HTTP %ld", http_code);
        free(resp.data);
        return false;
    }

    cJSON *root = cJSON_Parse(resp.data);
    free(resp.data);
    if (!root) {
        if (error) snprintf(error, 160, "Invalid JSON response.");
        return false;
    }
    const char *raw_text = NULL;
    if (anthropic) {
        const cJSON *content = cJSON_GetObjectItemCaseSensitive(root, "content");
        if (cJSON_IsArray(content)) {
            const cJSON *blk = cJSON_GetArrayItem(content, 0);
            const cJSON *txt = blk ? cJSON_GetObjectItemCaseSensitive(blk, "text") : NULL;
            if (cJSON_IsString(txt))
                raw_text = txt->valuestring;
        }
    } else {
        const cJSON *choices = cJSON_GetObjectItemCaseSensitive(root, "choices");
        if (cJSON_IsArray(choices)) {
            const cJSON *c0 = cJSON_GetArrayItem(choices, 0);
            const cJSON *msg = c0 ? cJSON_GetObjectItemCaseSensitive(c0, "message") : NULL;
            const cJSON *txt = msg ? cJSON_GetObjectItemCaseSensitive(msg, "content") : NULL;
            if (cJSON_IsString(txt))
                raw_text = txt->valuestring;
        }
    }
    bool ok = false;
    if (raw_text && *raw_text) {
        hub_ai_strip_think_tags(raw_text, out_utf8, out_cap);
        if (out_utf8[0]) {
            cache_store(ckey, out_utf8);
            ok = true;
        }
    }
    cJSON_Delete(root);
    if (!ok && error)
        snprintf(error, 160, "Empty translation response.");
    return ok;
#endif
}
