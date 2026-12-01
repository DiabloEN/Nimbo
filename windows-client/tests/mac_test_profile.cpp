// Linked ONLY into nimbo_mac_desktop_integration_tests. The production library's
// profile object is not extracted: this TU supplies its original public methods,
// replacing only disk protection with an ephemeral test-process encryption key.
// This permits synthetic UI tests without accessing or creating a user's Keychain item.
#define protect nimboUnusedProductionProtect
#define unprotect nimboUnusedProductionUnprotect
#include "../desktop/profile.cpp"
#undef protect
#undef unprotect
namespace DesktopProfile {
namespace {
const QByteArray& integrationKey() { static const SensitiveBytes key(randomBytes(32));return key.value; }
const QByteArray integrationMarker=QByteArrayLiteral("NIMBO-QA-EPHEMERAL\x01");
}
QByteArray protect(const QByteArray& plain) {
    const auto iv=randomBytes(12);
    return integrationMarker+iv+aesGcm(true,plain,integrationKey(),iv,integrationMarker);
}
QByteArray unprotect(const QByteArray& cipher) {
    if(!cipher.startsWith(integrationMarker) || cipher.size()<integrationMarker.size()+28)fail();
    const auto iv=cipher.mid(integrationMarker.size(),12);
    return aesGcm(false,cipher.mid(integrationMarker.size()+12),integrationKey(),iv,integrationMarker);
}
}
