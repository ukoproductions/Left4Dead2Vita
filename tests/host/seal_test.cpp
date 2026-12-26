// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.1 sealed messages (net/seal.h) against the examples of the documents that lay the methods down, and against
// another implementation.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../../source/net/seal.h"
#include "test.h"

namespace {

using Bytes = std::vector<uint8_t>;
Bytes hex(const std::string& s) {
    Bytes b;
    auto v = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
    for (size_t i = 0; i + 1 < s.size(); i += 2) b.push_back(static_cast<uint8_t>(v(s[i]) << 4 | v(s[i + 1])));
    return b;
}
std::string text(const uint8_t* p, size_t n) {
    std::string s;
    for (size_t i = 0; i < n; ++i) s += "0123456789abcdef"[p[i] >> 4], s += "0123456789abcdef"[p[i] & 15];
    return s;
}
std::string shared(const std::string& secret, const std::string& theirs) {
    uint8_t out[32];
    net::x25519(out, hex(secret).data(), hex(theirs).data());
    return text(out, 32);
}

// [Obs] made with python3-cryptography 46.0.5 (OpenSSL).
const struct { const char *a, *b, *shared; } kPairs[] = {
    {"e464eefffee3bf1642c32b4e2ba314599541a0006b73ca68ee173e96c2c3f6b4", "329b334665b3fd58703174c4f4e303972fc9733ef193f3e7e949fcb2ded8ee7e", "b74b7726c67647b54c1f8b56b43bf303c15acaf1f3d59327be77d96da8686123"},
    {"8b834b2dd8007a11f80db654924ffb3b86cf1d57ffbfb64c2158ceecd67e4ccd", "c3cc432b26ea10d3eab7974e80e0e60a45728f8cbfbce08cacd9c75cf1376b40", "84aa088f9b30b5314ca32ae672eb2f6f5fd8d50cb19400d0810565e7cd98573c"},
    {"b837d4c1842cb390dd93b6066d42a0fa1de0a52a86bc61d74f4d9e7ebe19662a", "26c717b61db1214cc881118f3cbec4741ee0920ea4545554ca52c2679931d388", "a7bfece9f9c8347f41cf20addb32ea53243ce3851f44bda7d727efc21dcb4324"},
    {"c993e206fd3f9f76fe60538558b76bdc3861c5d7c9b168379e90a0dd77d18758", "ab192d6023584bde321615f9bcbbbb08645dddadbf71018bf467df00203f3584", "f52c8e7e9d687826f57f6c12c5b6fb9e903410504e5bdee15aed8f6aff7cf058"},
    {"15b1c2d2e01ef09a88cf7dd5c6e970e3f9e63af5ecba98507b4451c98880ab83", "181e0271a2fcafac7804d746b6cd62e4388ca2ad1d0fda55c4dd656d18bb1ac6", "210194eb035dd8ba3a07ee7611a60193a54cb4a5cc02618bc322489011f35218"},
    {"b922a332f61bc1af5ebe6ba9a69fbc667ffec9baf721ae4cfa3690f60e68be3b", "651c29a4e89aaf29fe9e129868da6521f14b25cdcbe9e97cb49ad27b19e3a08c", "dae9ea20779e39f4cd325889da7481131081146732c6942a6cde201c0d97d91c"},
    {"7ef98ea0ad6c53ad3e3afa8167db4a10345ee263a13d8a54e914f6c9806df581", "b415f760a180bd42e144448491bf4dd780e17618b7a2697a7705673a941fa72d", "cab7e42aef361ee56610098fff507edb2df548f4f841bc0bf05c1c9a0ba0ff13"},
    {"b2df437466fed1055440636f5fef81f30cb7e4168550d8df287114e5aa040568", "5522cf9dd17760e15224aab8a98c5b143da051d59d4f2f9d34e9cfdfa055aa62", "8bdd231eb53c9b9f3b3594d7502ccf905cac0d246b47973d50c0068d997db93f"},
    {"ede628b1a0a5237d3d8adff1a15f0e0c4f519d54c010ca79cfbe20ac7942aa1f", "3c998a4cd88a867f3aa90b891e256dd7f40609089d8e1c4e6a062339a28272ca", "bf244a8d3dc525435f1e223e8aca3610cd343cde3d8282067c39bcaf1e60467f"},
    {"6d9f4496fd8ce0909f2c1a8c6960c3f43fdc9c13756700022658003c53ffb11c", "15eb2aa46ef719252407fb3f4f78e407ac1926caf96781d2990dff2c35d27f60", "02d3e5eae410c9027c3dbea12ac7b444a9e39eeb6e888aad37f54952f001c60a"},
    {"d97b41fe716bda87de0d07493a5c9688e1e629c2e26c7332dd6fd258010b1cd1", "4654832ac114d5841e96f92b79bdcad68ea561ef13e9a77a6465bc76cebc21b9", "cc74a8e388ebe66fabaa959620a163b0ddacf44742e5bc801d3fe24fe006c64b"},
    {"894626d701d82bc655bb9bba8fba476040ce64c58725587dbffbf63626b78a87", "9e9ed0595220830cdae2a539b657ffa30eefe7493541a13030b4ae0453d1d03b", "d000945300539b8d02580150a6715872d21a2e9709f474e38a88fef145944f6e"},
};
const struct { const char *key, *nonce, *extra, *text, *sealed; } kSealed[] = {
    {"42efc95af66e11458d5bf7a1223e22e9ae71ae206aa3f4766c88e8a8857fc986", "4ce9d1195d4a58e32c625eb0", "", "", "c2504b2508f6a8b5ecb81e6045ae070c"},
    {"ffb5c2fcef7252b11bef60c1e68edb475e70fc9d2b5ae1c3c2178d5199c62ecd", "20a3b80e1cb4f5a64ee074c5", "", "ed", "f84048ba3cdbbabf7a443e2a5d71637a06"},
    {"5be74dfb1f71945e369701d4b299c858a5cd5c51f31ebc0ccc488d800ad54429", "6da96791ddce6a422db60686", "3395c8", "898536a8b69d5228e968bb1b7ba448", "44be6fb2ef81cff93addc125f8b6ed8a8ae4f4763fea3231a8f1471d2f7431"},
    {"d6ec4da46bc30729fedcb9050b3c9ba5e4c1abeaf91dd8a4e15ce5dce008c505", "91882f816f8270d277ade034", "17f9750c59e24581a3a2bd0b8682358b", "c503cc03b9f8f15467fbd8fb3902e2e6", "7051693fd5ca4f01018cc5f7778c141afb5dd4bcb53104b889d893202c63c063"},
    {"90f579e4428dd68dd22e203c931d66590f0f859b6b7b95a8d6884e217f7a070c", "2d627822da00887ad8bb1b58", "c2", "177cc826b0ad1767a47ec2db0e98a0662e", "fb638efee62a3de0171626a6fc747cd8053f25eddeb83146b87bca8346e991cb97"},
    {"2c5f520278af1ad55392367a56e69aaf2d8dcb138a8f9b56376f414a98df2f0f", "38668e16dd2b362138fcf2fa", "06b2349da2b3d36c95f4ccdb1741261847552ec2", "889695d2c0d9c9b5291e768f3fdd394978cd6db4cdcb2392a83d38cbb7ca2449a8509967e03e5b26d964cdf94fdb03e75d7dfab3fddb63d239ff495abff0e7", "c37032e0c20d0e243502d9e465da3bf853ca33d41631d61af226255ccdaa5d0d3f6fbc8d2bcbcd2901df7dcc05468c679a4879ed7c304c0b87a77b660a5b21b52d09566d015b906ef404a995b38859"},
    {"8d84661acaa30e0358aea27b943da2fd6c32f3fa5ca8fa1910bd2ff558498726", "0909d3f7a66dc69bd6c66b39", "0296279956", "76b646ae3bf9ccbea5eb3ffc9bf50c5ba72954040e4ecce17f35f066e1426d389453d2ec9911ea3cf0793eaecf896bb730ca91de5ace8388a17d4a8d3b41e35b", "e98ef1c3c8205c67cc587340f1cd051c2adb286f34659d3a61d5b8c088e99386c39a24f45932401a184475608fe4c05605281a74328b49c6964f652a05a37138fac6c414b97a5666ff9926ff11e08300"},
    {"11ae3a84ff0a8664bd270a92802e4f20205127c461a3c589e482ab8d7b5c12f5", "67aa49902f83df81bb6c04ee", "12062bac766e56e6dcf6cc620676844f982bac2325fa91758eb384c7a4be57ec02", "4434ca1bdb14e3b97459a847dc4f1dd1a81d969d5b2818ec47860f3e1a62c8439a8c489e4bd3a6a8872fc565ce3744043ef08d218e25de5d80cd457f3aa8258ba9", "987579688fc926a5c716cbbdf23aebca59c931c91a93ed2a71d725349d7d16537845cedd37117927326b1545c45e3c87ee2b2a01666ca024ce22f29f108992d052408eb8a8a9b9d0ba9ba0cb1294c7a73d"},
    {"de2af3b8e683eb0e13bbdc88137ad9082c7ae9e765fbd592fb797eb1f900e0d4", "25d00c4a50a91e532fe58115", "ae2c6ce1842f30f697d1bfa8", "b2be949102c24ebb236ca6f6466d6feabd6724d17a7408619c2b230331203490aa942975e430a750c23297a5494b24b8163c0106f7173072874e68ceb25a87641617f306d549777fc3e25f7705aeda6f94091787a6e18bd13514f7a2f8fa74b926052667b62386a24754a952cd5223b7f6ec0759ef6835a77835001737d578174bc2", "064d1be27a2206a2a29408d608160304d049d67ce67cb52642962f63293e9bd1e5b480c75e79fdc1c224ba66ef668033d34a94d67bb3fca4bbd6a864e54896e6352b42011ec08d994d5d561ad132dd0b2f9288216ee8d16149d26f2c6cbcb326f852eacca8fef9fa2cead472eff53aab0b7812fd7ebd266cf70f54e9366c54b2c38c8cd47f451aae4ff8f8aa92a9329ca619"},
};
const struct { int n; const char* hash; } kHashes[] = {  // of the bytes 0, 1, 2 ... n - 1 (each modulo 251)
    {0, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"},
    {1, "6e340b9cffb37a989ca544e6bb780a2c78901d3fb33738768511a30617afa01d"},
    {3, "ae4b3280e56e2faf83f414a6e3dabe9d5fbe18976544c05fed121accb85b53fc"},
    {55, "463eb28e72f82e0a96c0a4cc53690c571281131f672aa229e0d45ae59b598b59"},
    {56, "da2ae4d6b36748f2a318f23e7ab1dfdf45acdc9d049bd80e59de82a60895f562"},
    {57, "2fe741af801cc238602ac0ec6a7b0c3a8a87c7fc7d7f02a3fe03d1c12eac4d8f"},
    {63, "29af2686fd53374a36b0846694cc342177e428d1647515f078784d69cdb9e488"},
    {64, "fdeab9acf3710362bd2658cdc9a29e8f9c757fcf9811603a8c447cd1d9151108"},
    {65, "4bfd2c8b6f1eec7a2afeb48b934ee4b2694182027e6d0fc075074f2fabb31781"},
    {119, "da18797ed7c3a777f0847f429724a2d8cd5138e6ed2895c3fa1a6d39d18f7ec6"},
    {120, "f52b23db1fbb6ded89ef42a23ce0c8922c45f25c50b568a93bf1c075420bbb7c"},
    {128, "471fb943aa23c511f6f72f8d1652d9c880cfa392ad80503120547703e56a2be5"},
    {1000, "4e4c294b331f7a2099a379bec34b9f9fc03dc46ab465d998f4d683da53487e6d"},
};

}  // namespace

TEST(both_ends_get_the_same_secret) {
    // [RFC 7748] 5.2 and 6.1
    CHECK(shared("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4", "e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c") ==
          "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552");
    CHECK(shared("4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d", "e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493") ==
          "95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957");
    const std::string a = "77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a", b = "5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb";
    uint8_t pa[32], pb[32];
    net::x25519_public(pa, hex(a).data());
    net::x25519_public(pb, hex(b).data());
    CHECK(text(pa, 32) == "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a");
    CHECK(text(pb, 32) == "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f");
    CHECK(shared(a, text(pb, 32)) == "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742" && shared(b, text(pa, 32)) == shared(a, text(pb, 32)));
    // 5.2: a thousand times one after the other.
    uint8_t k[32] = {9}, u[32] = {9};
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 1000; ++i) {
        uint8_t r[32];
        net::x25519(r, k, u);
        memcpy(u, k, 32);
        memcpy(k, r, 32);
        if (i == 0) CHECK(text(k, 32) == "422c8e7a6227d7bca1350b3e2bb7279f7897b87bb6854b783c60e80311ae3079");
    }
    CHECK(text(k, 32) == "684cf59ba83309552800ef566f2f4d3c1c3887c49360e3875f2eb94d99532c51");
    std::printf("  %.0f us each on this computer (with the checks in)\n", std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / 1000);
    for (const auto& c : kPairs) {
        uint8_t p[32];
        net::x25519_public(p, hex(c.b).data());
        CHECK(shared(c.a, text(p, 32)) == c.shared);
        net::x25519_public(p, hex(c.a).data());
        CHECK(shared(c.b, text(p, 32)) == c.shared);
    }
    // Numbers of the field that are not written the shortest way (p + 9 is 9), and nothing at all.
    CHECK(shared(a, "f6ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f") == text(pa, 32));
    CHECK(shared(a, std::string(64, '0')) == std::string(64, '0'));
}

TEST(what_is_sealed_can_be_read_with_the_key_alone) {
    // [RFC 8439] 2.8.2
    const std::string words = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
    const Bytes key = hex("808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f"), nonce = hex("070000004041424344454647"), extra = hex("50515253c0c1c2c3c4c5c6c7");
    Bytes out(words.size() + net::kSealTag);
    net::seal(key.data(), nonce.data(), extra.data(), extra.size(), reinterpret_cast<const uint8_t*>(words.data()), words.size(), out.data());
    CHECK(text(out.data(), 32) == "d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d6");
    CHECK(text(out.data() + words.size(), 16) == "1ae10b594f09e26a7e902ecbd0600691");
    for (const auto& c : kSealed) {
        const Bytes k = hex(c.key), n = hex(c.nonce), e = hex(c.extra), t = hex(c.text);
        Bytes s(t.size() + net::kSealTag), back(t.size() + 1);
        net::seal(k.data(), n.data(), e.data(), e.size(), t.data(), t.size(), s.data());
        CHECK(text(s.data(), s.size()) == c.sealed);
        CHECK(net::unseal(k.data(), n.data(), e.data(), e.size(), s.data(), s.size(), back.data()));
        CHECK(t.empty() || memcmp(back.data(), t.data(), t.size()) == 0);
        // A single bit anywhere, another key, nonce or extra, or a piece missing: refused.
        for (size_t bit = 0; bit < s.size() * 8; bit += 7) {
            s[bit / 8] ^= static_cast<uint8_t>(1u << (bit & 7));
            CHECK(!net::unseal(k.data(), n.data(), e.data(), e.size(), s.data(), s.size(), back.data()));
            s[bit / 8] ^= static_cast<uint8_t>(1u << (bit & 7));
        }
        for (size_t cut = 0; cut < s.size(); cut += 5) CHECK(!net::unseal(k.data(), n.data(), e.data(), e.size(), s.data(), cut, back.data()));
        Bytes k2 = k, n2 = n;
        k2[31] ^= 1;
        n2[0] ^= 1;
        CHECK(!net::unseal(k2.data(), n.data(), e.data(), e.size(), s.data(), s.size(), back.data()));
        CHECK(!net::unseal(k.data(), n2.data(), e.data(), e.size(), s.data(), s.size(), back.data()));
        if (!e.empty()) CHECK(!net::unseal(k.data(), n.data(), e.data(), e.size() - 1, s.data(), s.size(), back.data()));
    }
}

TEST(hashes_are_right_at_every_length) {
    for (const auto& c : kHashes) {
        Bytes b;
        for (int i = 0; i < c.n; ++i) b.push_back(static_cast<uint8_t>(i % 251));
        uint8_t out[32];
        net::sha256(b.data(), b.size(), out);
        CHECK(text(out, 32) == c.hash);
    }
}

TEST_MAIN()
