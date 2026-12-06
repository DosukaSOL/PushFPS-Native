// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// The public half of the key PushFPS Native's releases are signed with (RSA 3072, RSA-PSS with SHA-256
// and a 32-byte salt, over SHA256SUMS.txt). The private half is only in the repository's secret
// UPDATE_SIGNING_KEY, used by the release job; it is never in the repository. An update whose list is
// not signed with this key is never installed. Fingerprint (SHA-256 of the DER key, first 16 hex): 01a5c79c632e7296.
#pragma once

namespace pfn::launcher {

inline constexpr const char kUpdatePublicKey[] =
    "-----BEGIN PUBLIC KEY-----\n"
    "MIIBojANBgkqhkiG9w0BAQEFAAOCAY8AMIIBigKCAYEAm6+Q0YD2ydzN2HYqmzUo\n"
    "1wWuyrHfXo6RY8flXnCKHOpOxeFxqfuVVKu/paeOMInA7pBksWG3rZ4AWBAE9KjL\n"
    "e5kEoEGkbvOjcykUnCpZqDyfJS4f8tzNaiBDF7eOEviWqhItAr70oSE0ciIzFb6J\n"
    "OE9wefTuqlD1fz6wLGX/1WteHGziYiIqCv/qriOjFkeoJjxI3OO+tnKt20mCC9W3\n"
    "N9mmjiyPc7fJ/8XJC8suW4RNUYsZWk6l6bGhDV8Bh84IMuxUq+vqBSg1Nf2gCxFF\n"
    "oVqIPSjeAxPPtQmULvHEB6miSdc/HyRWaHmFil0J9xxiLy66SETphLqmhiKhud7J\n"
    "VRwEunXnSD1Xr0/IexBhcJ1zdcNiZAm8bBr1hP02J4GBC35vV1oCrSb/BX5ru3Ia\n"
    "CKYj+T2lkqxJQkmDKQFXCtbv5CQdTluRAmfkzw9OSMH1D24cc0/r4fZG6n1ShiQ1\n"
    "jXDBuLkZWtKbrr70OzDV37URhWFmeQttLx6YVZhSxatRAgMBAAE=\n"
    "-----END PUBLIC KEY-----\n";

}  // namespace pfn::launcher
