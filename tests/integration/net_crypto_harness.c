/* runtime/wzmnet.c: the message encryption against published vectors, the port filter and the proxies; exits 0 when all is well. */
#include "../../runtime/wzmnet.c"

const char *rt_setting(const char *sec, const char *key, const char *def) { (void)sec; (void)key; return def; }
int rt_setting_set(const char *sec, const char *key, const char *val) { (void)sec; (void)key; (void)val; return 0; }
int rt_settings_save(void) { return 0; }

static void is_hex(const uint8_t *got, size_t n, const char *want, const char *what) {
    char hex[200]; c_hex(hex, got, n);
    if (strcmp(hex, want)) { fprintf(stderr, "FAILED: %s\n got %s\nwant %s\n", what, hex, want); exit(1); }
}
static void check(int ok, const char *what) { if (!ok) { fprintf(stderr, "FAILED: %s\n", what); exit(1); } }

static void ports_and_proxies(void) {
    check(own_port(3074) && !own_port(28960) && !own_port(28975), "ports before the target names its own");
    wzmnet_target_ports(28960, 28969, 28999);
    check(game_port(28961) && !game_port(28975) && own_port(28975) && !own_port(29000) && !own_port(0), "the target's ports");
    uint16_t first = proxy_for(0, 1000)->lport;
    for (int i = 1; i < MAXPROXY; i++) check(proxy_for(0, (uint16_t)(1000 + i)) != NULL, "a proxy for each sender");
    check(proxy_for(1, 5000) == NULL, "busy proxies stay with their sender");
    proxies[0].used -= 60;
    Proxy *x = proxy_for(1, 5000);
    check(x && x->peer == 1 && x->lport != first, "a new sender gets a new port");
}

int main(void) {
    ports_and_proxies();
    uint8_t out[64], a[32], b[32], a_pub[32], b_pub[32], k1[32], k2[32];
    c_sha512(out, (const uint8_t *)"abc", 3);   /* FIPS 180-4 */
    is_hex(out, 64, "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f", "SHA-512");

    /* RFC 7748, section 6.1 */
    c_unhex(a, "77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a", 32);
    c_unhex(b, "5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb", 32);
    c_x25519(a_pub, a, NULL); c_x25519(b_pub, b, NULL);
    is_hex(a_pub, 32, "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a", "X25519 public key");
    is_hex(b_pub, 32, "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f", "X25519 public key");
    c_x25519(out, a, b_pub);
    is_hex(out, 32, "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742", "X25519 shared secret");
    memset(out, 0, 32); check(!c_x25519(k1, a, out), "a zero public key is refused");

    /* the box key and message of NaCl's own tests (tests/box.c) */
    check(c_shared(k1, b_pub, a) && c_shared(k2, a_pub, b) && !memcmp(k1, k2, 32), "both sides get the same key");
    is_hex(k1, 32, "1b27556473e985d462cd51197a9a46c76009549eac6474f206c4ee0844f68389", "box key");
    uint8_t nonce[24], msg[131], box[131 + 16], back[131];
    c_unhex(nonce, "69696ee955b62b73cd62bda875fc73d68219e0036b7a0b37", 24);
    c_unhex(msg, "be075fc53c81f2d5cf141316ebeb0c7b5228c52a4c62cbd44b66849b64244ffce5ecbaaf33bd751a1ac728d45e6c61296cdc3c01233561f41db66cce314adb310e3be8250c46f06dceea3a7fa1348057e2f6556ad6b1318a024a838f21af1fde048977eb48f59ffd4924ca1c60902e52f0a089bc76897040e082f937763848645e0705", 131);
    c_seal(box, msg, sizeof msg, nonce, k1);
    is_hex(box, 16, "f3ffc7703f9400e52a7dfb4b3d3305d9", "box tag");
    is_hex(box + 16, 16, "8e993b9f48681273c29650ba32fc76ce", "box text");
    check(c_open(back, box, sizeof box, nonce, k2) && !memcmp(back, msg, sizeof msg), "the other side reads the message");
    box[40] ^= 1; check(!c_open(back, box, sizeof box, nonce, k2), "a changed message is refused");
    return 0;
}
