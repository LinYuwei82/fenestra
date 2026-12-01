#pragma once

// macOS 文本转换辅助：NSString 与 UTF-8 / JS 字面量互转。
#include <Cocoa/Cocoa.h>

#include <string>
#include <string_view>

namespace cocoa_detail {

inline std::string to_utf8(NSString* text) {
    if (text == nil) {
        return {};
    }
    const char* raw = text.UTF8String;
    return raw == nullptr ? std::string{} : std::string(raw);
}

inline NSString* to_ns(std::string_view text) {
    return [[NSString alloc] initWithBytes:text.data()
                                    length:text.size()
                                  encoding:NSUTF8StringEncoding];
}

// 生成 JS 字符串字面量，供 evaluateJavaScript 注入下行消息。
inline NSString* js_string_literal(NSString* text) {
    NSMutableString* out = [NSMutableString stringWithString:@"\""];
    for (NSUInteger i = 0; i < text.length; ++i) {
        const unichar c = [text characterAtIndex:i];
        switch (c) {
            case '"':
                [out appendString:@"\\\""];
                break;
            case '\\':
                [out appendString:@"\\\\"];
                break;
            case '\n':
                [out appendString:@"\\n"];
                break;
            case '\r':
                [out appendString:@"\\r"];
                break;
            case '\t':
                [out appendString:@"\\t"];
                break;
            default:
                if (c < 0x20) {
                    [out appendFormat:@"\\u%04x", c];
                } else {
                    [out appendFormat:@"%C", c];
                }
                break;
        }
    }
    [out appendString:@"\""];
    return out;
}

}  // namespace cocoa_detail
