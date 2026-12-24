/* Copyright (C) 2026 AliceHub Contributors
 *
 * Native NSURLSession HTTP backend for xsystem4 HTTPDownloader HLL on iOS and macOS.
 * Preserves raw response bytes (e.g. GBK/SJIS) without UTF-8 transcoding.
 */

#import <Foundation/Foundation.h>
#include "http_downloader.h"

#define APPLE_HTTP_MAX_RESPONSE_BYTES (16u * 1024u * 1024u)

static NSURLSession *apple_http_session(void)
{
    static NSURLSession *session = nil;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        NSURLSessionConfiguration *cfg = [NSURLSessionConfiguration ephemeralSessionConfiguration];
        cfg.requestCachePolicy = NSURLRequestReloadIgnoringLocalCacheData;
        cfg.URLCache = nil;
        cfg.timeoutIntervalForRequest = 12.0;
        cfg.timeoutIntervalForResource = 12.0;
        cfg.HTTPAdditionalHeaders = @{ @"User-Agent": @"AliceHub" };
        session = [NSURLSession sessionWithConfiguration:cfg];
    });
    return session;
}

static NSMutableDictionary<NSNumber *, NSURLSessionDataTask *> *apple_http_tasks(void)
{
    static NSMutableDictionary<NSNumber *, NSURLSessionDataTask *> *tasks = nil;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        tasks = [NSMutableDictionary dictionary];
    });
    return tasks;
}

bool alicehub_apple_http_start(uint32_t req_id, bool is_post,
                               const char *url,
                               const uint8_t *body, size_t body_len)
{
    if (!url || !*url)
        return false;

    @autoreleasepool {
        NSString *urlStr = [NSString stringWithUTF8String:url];
        if (!urlStr)
            urlStr = [[NSString alloc] initWithBytes:url length:strlen(url) encoding:NSISOLatin1StringEncoding];
        NSURL *nsUrl = urlStr ? [NSURL URLWithString:urlStr] : nil;
        if (!nsUrl)
            return false;

        NSString *scheme = nsUrl.scheme.lowercaseString;
        if (![scheme isEqualToString:@"http"] && ![scheme isEqualToString:@"https"])
            return false;

        NSMutableURLRequest *req = [NSMutableURLRequest requestWithURL:nsUrl];
        req.cachePolicy = NSURLRequestReloadIgnoringLocalCacheData;
        req.timeoutInterval = 12.0;
        req.HTTPMethod = is_post ? @"POST" : @"GET";
        if (is_post) {
            [req setValue:@"application/x-www-form-urlencoded" forHTTPHeaderField:@"Content-Type"];
            req.HTTPBody = (body && body_len > 0)
                ? [NSData dataWithBytes:body length:body_len]
                : [NSData data];
        }

        NSNumber *key = @(req_id);
        NSMutableDictionary<NSNumber *, NSURLSessionDataTask *> *tasks = apple_http_tasks();
        NSURLSessionDataTask *task = [apple_http_session() dataTaskWithRequest:req
            completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
                @synchronized (tasks) {
                    [tasks removeObjectForKey:key];
                }
                bool ok = false;
                const uint8_t *bytes = NULL;
                size_t len = 0;
                if (!error && [response isKindOfClass:[NSHTTPURLResponse class]]) {
                    NSInteger status = ((NSHTTPURLResponse *)response).statusCode;
                    if (status >= 200 && status < 300 && data.length <= APPLE_HTTP_MAX_RESPONSE_BYTES) {
                        ok = true;
                        bytes = (const uint8_t *)data.bytes;
                        len = (size_t)data.length;
                    }
                }
                alicehub_xsystem4_http_complete(req_id, ok, bytes, len);
            }];
        if (!task)
            return false;

        @synchronized (tasks) {
            tasks[key] = task;
        }
        [task resume];
        return true;
    }
}

void alicehub_apple_http_cancel(uint32_t req_id)
{
    @autoreleasepool {
        NSNumber *key = @(req_id);
        NSMutableDictionary<NSNumber *, NSURLSessionDataTask *> *tasks = apple_http_tasks();
        NSURLSessionDataTask *task = nil;
        @synchronized (tasks) {
            task = tasks[key];
            [tasks removeObjectForKey:key];
        }
        [task cancel];
    }
}
