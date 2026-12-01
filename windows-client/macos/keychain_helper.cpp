// Immutable helper: its stable code hash keeps login Keychain access across app
// rebuilds. Only a parent signed by our certificate with Nimbo's identifier may
// request a key. No sockets, temporary plaintext files or long-lived process.
#include <Security/Security.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CommonCrypto/CommonDigest.h>
#include <array>
#include <cstdio>
#include <cstring>
#include <unistd.h>
#include <cerrno>
#include <sys/stat.h>

namespace {
template<class T> class Owned {
public:
    T value=nullptr;
    ~Owned(){if(value)CFRelease(value);}
    Owned()=default;
    Owned(const Owned&)=delete;
    Owned& operator=(const Owned&)=delete;
};
void wipe(void* data,size_t size){volatile auto* p=static_cast<volatile unsigned char*>(data);while(size--)*p++=0;}
bool parentIsNimbo(){
    const pid_t parent=getppid();
    struct stat output{};
    if(parent<=1 || fstat(STDOUT_FILENO,&output)!=0 || (!S_ISFIFO(output.st_mode)&&!S_ISSOCK(output.st_mode)))return false;
    Owned<SecCodeRef> self;
    Owned<SecStaticCodeRef> staticSelf;
    Owned<CFDictionaryRef> info;
    if(SecCodeCopySelf(kSecCSDefaultFlags,&self.value)!=errSecSuccess ||
       SecCodeCopyStaticCode(self.value,kSecCSDefaultFlags,&staticSelf.value)!=errSecSuccess ||
       SecCodeCopySigningInformation(staticSelf.value,kSecCSSigningInformation,&info.value)!=errSecSuccess)return false;
    auto certificates=static_cast<CFArrayRef>(CFDictionaryGetValue(info.value,kSecCodeInfoCertificates));
    if(!certificates || CFGetTypeID(certificates)!=CFArrayGetTypeID() || CFArrayGetCount(certificates)<1)return false;
    Owned<CFDataRef> der;
    der.value=SecCertificateCopyData(static_cast<SecCertificateRef>(const_cast<void*>(CFArrayGetValueAtIndex(certificates,0))));
    if(!der.value)return false;
    std::array<unsigned char,CC_SHA1_DIGEST_LENGTH> digest{};
    CC_SHA1(CFDataGetBytePtr(der.value),CC_LONG(CFDataGetLength(der.value)),digest.data());
    char hex[CC_SHA1_DIGEST_LENGTH*2+1]{};
    for(size_t i=0;i<digest.size();++i)std::snprintf(hex+i*2,3,"%02x",digest[i]);
    Owned<CFStringRef> requirementText;
    requirementText.value=CFStringCreateWithFormat(nullptr,nullptr,
        CFSTR("identifier \"com.nimbo.desktop\" and certificate leaf = H\"%s\""),hex);
    Owned<SecRequirementRef> requirement;
    if(!requirementText.value || SecRequirementCreateWithString(requirementText.value,kSecCSDefaultFlags,&requirement.value)!=errSecSuccess)return false;
    Owned<CFNumberRef> pid;
    pid.value=CFNumberCreate(nullptr,kCFNumberIntType,&parent);
    const void* keys[]={kSecGuestAttributePid};const void* values[]={pid.value};
    Owned<CFDictionaryRef> attrs;
    attrs.value=CFDictionaryCreate(nullptr,keys,values,1,&kCFTypeDictionaryKeyCallBacks,&kCFTypeDictionaryValueCallBacks);
    Owned<SecCodeRef> guest;
    return attrs.value && SecCodeCopyGuestWithAttributes(nullptr,attrs.value,kSecCSDefaultFlags,&guest.value)==errSecSuccess &&
        SecCodeCheckValidity(guest.value,kSecCSDefaultFlags,requirement.value)==errSecSuccess && getppid()==parent;
}
int key(bool create,bool qa,bool erase){
    // SecItem's no-UI key alone does not cover the legacy login Keychain ACL UI.
    if(SecKeychainSetUserInteractionAllowed(false)!=errSecSuccess)return 3;
    const void* keys[]={kSecClass,kSecAttrService,kSecAttrAccount,kSecUseAuthenticationUI,kSecReturnData,kSecMatchLimit};
    const void* values[]={kSecClassGenericPassword,
        qa?CFSTR("app.nimbo.desktop.qa-profile-key"):CFSTR("app.nimbo.desktop.local-storage"),
        CFSTR("profile-encryption-v1"),kSecUseAuthenticationUIFail,kCFBooleanTrue,kSecMatchLimitOne};
    Owned<CFMutableDictionaryRef> query;
    query.value=CFDictionaryCreateMutable(nullptr,0,&kCFTypeDictionaryKeyCallBacks,&kCFTypeDictionaryValueCallBacks);
    if(!query.value)return 3;
    for(int i=0;i<6;++i)CFDictionarySetValue(query.value,keys[i],values[i]);
    if(erase){
        if(!qa)return 2;
        CFDictionaryRemoveValue(query.value,kSecReturnData);CFDictionaryRemoveValue(query.value,kSecMatchLimit);
        const auto status=SecItemDelete(query.value);
        return status==errSecSuccess||status==errSecItemNotFound?0:3;
    }
    Owned<CFTypeRef> found;
    auto status=SecItemCopyMatching(query.value,&found.value);
    std::array<unsigned char,32> secret{};
    if(status==errSecSuccess){
        if(!found.value || CFGetTypeID(found.value)!=CFDataGetTypeID())return 3;
        const auto data=static_cast<CFDataRef>(found.value);
        if(CFDataGetLength(data)!=32)return 3;
        std::memcpy(secret.data(),CFDataGetBytePtr(data),32);
    }else if(status==errSecItemNotFound && create){
        if(SecRandomCopyBytes(kSecRandomDefault,secret.size(),secret.data())!=errSecSuccess)return 3;
        Owned<CFDataRef> data;
        data.value=CFDataCreate(nullptr,secret.data(),secret.size());
        if(!data.value){wipe(secret.data(),secret.size());return 3;}
        CFDictionaryRemoveValue(query.value,kSecReturnData);CFDictionaryRemoveValue(query.value,kSecMatchLimit);
        CFDictionarySetValue(query.value,kSecValueData,data.value);
        CFDictionarySetValue(query.value,kSecAttrLabel,qa?CFSTR("Nimbo QA synthetic local key"):CFSTR("Nimbo local profiles"));
        CFDictionarySetValue(query.value,kSecAttrAccessible,kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly);
        status=SecItemAdd(query.value,nullptr);
        if(status!=errSecSuccess){
            wipe(secret.data(),secret.size());
            return status==errSecDuplicateItem?key(false,qa,false):3;
        }
    }else return 3;
    size_t sent=0;
    while(sent<secret.size()){
        const auto n=write(STDOUT_FILENO,secret.data()+sent,secret.size()-sent);
        if(n<0 && errno==EINTR)continue;
        if(n<=0){wipe(secret.data(),secret.size());return 3;}
        sent+=size_t(n);
    }
    wipe(secret.data(),secret.size());return 0;
}
}
int main(int argc,char** argv){
    if(argc!=2 || !parentIsNimbo())return 2;
    const bool qa=std::strncmp(argv[1],"qa-",3)==0;
    const char* mode=qa?argv[1]+3:argv[1];
    if(std::strcmp(mode,"read") && std::strcmp(mode,"create") && !(qa&&!std::strcmp(mode,"delete")))return 2;
    const int result=key(!std::strcmp(mode,"create"),qa,!std::strcmp(mode,"delete"));
    if(result)std::fputs("Nimbo local profile key is unavailable.\n",stderr);
    return result;
}
