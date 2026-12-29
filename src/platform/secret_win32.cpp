// Domain: platform
#include "velox/base/wide.h"
#include "velox/platform/secret.h"

// wincred.h は windows.h の後でないと読めない。
// clang-format off
#include <windows.h>
#include <wincred.h>
// clang-format on

#include <algorithm>

namespace velox::platform {
namespace {

std::wstring target(std::string_view name) { return L"Velox/" + base::widen(name); }

} // namespace

std::optional<std::string> load_secret(std::string_view name) {
    PCREDENTIALW found = nullptr;
    if (!CredReadW(target(name).c_str(), CRED_TYPE_GENERIC, 0, &found)) return std::nullopt;
    std::string secret(found->CredentialBlobSize, '\0');
    std::copy_n(found->CredentialBlob, found->CredentialBlobSize, secret.begin());
    SecureZeroMemory(found->CredentialBlob, found->CredentialBlobSize);
    CredFree(found);
    return secret;
}

std::expected<void, std::string> store_secret(std::string_view name, std::string_view secret) {
    std::wstring where = target(name);
    std::wstring user = L"velox";
    std::string bytes(secret);
    CREDENTIALW credential{};
    credential.Type = CRED_TYPE_GENERIC;
    credential.TargetName = where.data();
    credential.CredentialBlobSize = static_cast<DWORD>(bytes.size());
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): バイト列として渡す (§C2.5)
    credential.CredentialBlob = reinterpret_cast<LPBYTE>(bytes.data());
    credential.Persist = CRED_PERSIST_LOCAL_MACHINE;
    credential.UserName = user.data();
    const BOOL stored = CredWriteW(&credential, 0);
    const DWORD error = stored ? 0 : GetLastError();
    SecureZeroMemory(bytes.data(), bytes.size());
    if (!stored)
        return std::unexpected("Windows の資格情報マネージャーに保存できません (" +
                               std::to_string(error) + ")");
    return {};
}

void forget_secret(std::string_view name) {
    CredDeleteW(target(name).c_str(), CRED_TYPE_GENERIC, 0);
}

} // namespace velox::platform
