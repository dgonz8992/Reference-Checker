#import <Foundation/Foundation.h>
#import <Security/Security.h>
#include "SpotifyClient.h"

namespace SpotifyCredentials
{
static NSMutableDictionary* query(const juce::String& clientID)
{
    NSString* account = [NSString stringWithUTF8String: clientID.toRawUTF8()];
    if (account == nil) account = @"";
    return [@{ (__bridge id) kSecClass: (__bridge id) kSecClassGenericPassword,
               (__bridge id) kSecAttrService: @"com.dgaudio.spotifyab.oauth",
               (__bridge id) kSecAttrAccount: account } mutableCopy];
}
juce::String load(const juce::String& clientID)
{
    @autoreleasepool
    {
        auto* q = query(clientID);
        q[(__bridge id) kSecReturnData] = @YES;
        q[(__bridge id) kSecMatchLimit] = (__bridge id) kSecMatchLimitOne;
        CFTypeRef result = nullptr;
        const auto code = SecItemCopyMatching((__bridge CFDictionaryRef) q, &result);
        [q release];
        if (code != errSecSuccess || result == nullptr) return {};
        auto* data = (__bridge NSData*) result;
        auto token = juce::String::fromUTF8(static_cast<const char*>([data bytes]), static_cast<int>([data length]));
        CFRelease(result);
        return token;
    }
}
bool save(const juce::String& clientID, const juce::String& token)
{
    @autoreleasepool
    {
        auto* q = query(clientID);
        auto* data = [NSData dataWithBytes: token.toRawUTF8() length: token.getNumBytesAsUTF8()];
        NSDictionary* update = @{ (__bridge id) kSecValueData: data };
        auto code = SecItemUpdate((__bridge CFDictionaryRef) q, (__bridge CFDictionaryRef) update);
        if (code == errSecItemNotFound)
        {
            q[(__bridge id) kSecValueData] = data;
            q[(__bridge id) kSecAttrAccessible] = (__bridge id) kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly;
            code = SecItemAdd((__bridge CFDictionaryRef) q, nullptr);
        }
        [q release];
        return code == errSecSuccess;
    }
}
void remove(const juce::String& clientID)
{
    @autoreleasepool
    {
        auto* q = query(clientID);
        SecItemDelete((__bridge CFDictionaryRef) q);
        [q release];
    }
}
juce::String secureRandom(int bytes)
{
    juce::MemoryBlock data(static_cast<size_t>(bytes));
    if (SecRandomCopyBytes(kSecRandomDefault, data.getSize(), data.getData()) != errSecSuccess) return {};
    return juce::Base64::toBase64(data.getData(), data.getSize()).replaceCharacter('+', '-').replaceCharacter('/', '_').removeCharacters("=");
}
}

namespace SpotifyPreferences
{
namespace
{
const auto domain = CFSTR("com.dgaudio.referencecheck");
const auto clientIDKey = CFSTR("spotifyClientID");
}
juce::String loadClientID()
{
    @autoreleasepool
    {
        // A fixed application domain shares this setting between Logic, its AU
        // hosting processes, and the standalone app rather than the host's defaults.
        CFPreferencesAppSynchronize(domain);
        auto value = CFPreferencesCopyAppValue(clientIDKey, domain);
        if (value == nullptr) return {};
        juce::String id;
        if (CFGetTypeID(value) == CFStringGetTypeID())
            id = juce::String::fromUTF8([(__bridge NSString*) value UTF8String]);
        CFRelease(value);
        return SpotifyClient::isValidClientID(id) ? id : juce::String{};
    }
}
bool saveClientID(const juce::String& id)
{
    if (!SpotifyClient::isValidClientID(id)) return false;
    const auto value = CFStringCreateWithCString(kCFAllocatorDefault, id.toRawUTF8(), kCFStringEncodingUTF8);
    if (value == nullptr) return false;
    CFPreferencesSetAppValue(clientIDKey, value, domain);
    CFRelease(value);
    return CFPreferencesAppSynchronize(domain);
}
}
