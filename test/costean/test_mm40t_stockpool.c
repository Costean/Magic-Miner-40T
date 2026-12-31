// Host test: stock Magic Miner pool carry-over checks (mm40t_stock_pool_check). Plain C so it needs only gcc.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "mm40t_core.h"

static int checks, fails;
#define CHECK_EQ(a, b) do { checks++; long long _a = (long long)(a), _b = (long long)(b); if (_a != _b) { fails++; printf("FAIL %s:%d: %s == %s (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, _a, _b); } } while (0)
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CK(url, port, user, pass, tls, cert) mm40t_stock_pool_check(url, port, user, pass, tls, cert, h, sizeof h)

static char *rep(char c, size_t n) { char *s = malloc(n + 1); memset(s, c, n); s[n] = 0; return s; }

int main(void)
{
    char h[300];
    const char *w = "bc1qexample.worker";
    CHECK_EQ(CK("pool.example.org", 3333, w, "x", 0, NULL), MM40T_STOCKPOOL_OK);
    CHECK(strcmp(h, "pool.example.org") == 0);
    /* prefixes and blanks are stripped */
    CHECK_EQ(CK("  stratum+tcp://pool.example.org ", 3333, w, NULL, 0, NULL), MM40T_STOCKPOOL_OK);
    CHECK(strcmp(h, "pool.example.org") == 0);
    CHECK_EQ(CK("STRATUM+SSL://a.b", 4333, w, "x", 1, NULL), MM40T_STOCKPOOL_OK);
    CHECK(strcmp(h, "a.b") == 0);
    /* nothing to carry over */
    CHECK_EQ(CK(NULL, 3333, w, "x", 0, NULL), MM40T_STOCKPOOL_NONE);
    CHECK_EQ(CK("", 3333, w, "x", 0, NULL), MM40T_STOCKPOOL_NONE);
    CHECK_EQ(CK("   ", 3333, w, "x", 0, NULL), MM40T_STOCKPOOL_NONE);
    CHECK_EQ(CK("pool.example.org", 3333, NULL, "x", 0, NULL), MM40T_STOCKPOOL_NONE);
    CHECK_EQ(CK("pool.example.org", 3333, "", "x", 0, NULL), MM40T_STOCKPOOL_NONE);
    CHECK_EQ(CK("pool.example.org", 3333, "replace-this-with-your-btc-address.bitaxe", "x", 0, NULL), MM40T_STOCKPOOL_NONE);
    /* bad values are refused, never half-copied */
    CHECK_EQ(CK("pool.example.org:3333", 3333, w, "x", 0, NULL), MM40T_STOCKPOOL_BAD_URL);
    CHECK_EQ(CK("pool.example.org/path", 3333, w, "x", 0, NULL), MM40T_STOCKPOOL_BAD_URL);
    CHECK_EQ(CK("pool exa.org", 3333, w, "x", 0, NULL), MM40T_STOCKPOOL_BAD_URL);
    CHECK_EQ(CK("po\"ol.org", 3333, w, "x", 0, NULL), MM40T_STOCKPOOL_BAD_URL);
    CHECK_EQ(CK("stratum+tcp://", 3333, w, "x", 0, NULL), MM40T_STOCKPOOL_BAD_URL);
    char *s = rep('a', 254);
    CHECK_EQ(CK(s, 3333, w, "x", 0, NULL), MM40T_STOCKPOOL_BAD_URL); free(s);
    s = rep('a', 253);
    CHECK_EQ(CK(s, 3333, w, "x", 0, NULL), MM40T_STOCKPOOL_OK); free(s);
    CHECK_EQ(CK("pool.example.org", 0, w, "x", 0, NULL), MM40T_STOCKPOOL_BAD_PORT);
    CHECK_EQ(CK("pool.example.org", 65535, w, "x", 0, NULL), MM40T_STOCKPOOL_OK);
    s = rep('u', 256);
    CHECK_EQ(CK("p.org", 1, s, "x", 0, NULL), MM40T_STOCKPOOL_BAD_USER); free(s);
    s = rep('u', 255);
    CHECK_EQ(CK("p.org", 1, s, "x", 0, NULL), MM40T_STOCKPOOL_OK); free(s);
    s = rep('p', 256);
    CHECK_EQ(CK("p.org", 1, w, s, 0, NULL), MM40T_STOCKPOOL_BAD_PASS); free(s);
    CHECK_EQ(CK("p.org", 1, w, "x", 3, NULL), MM40T_STOCKPOOL_BAD_TLS);
    CHECK_EQ(CK("p.org", 1, w, "x", 2, NULL), MM40T_STOCKPOOL_BAD_CERT);
    CHECK_EQ(CK("p.org", 1, w, "x", 2, ""), MM40T_STOCKPOOL_BAD_CERT);
    CHECK_EQ(CK("p.org", 1, w, "x", 2, "-----BEGIN CERTIFICATE-----"), MM40T_STOCKPOOL_OK);
    s = rep('c', 3001);
    CHECK_EQ(CK("p.org", 1, w, "x", 2, s), MM40T_STOCKPOOL_BAD_CERT); free(s);
    /* an output buffer that is too small is refused, not overflowed */
    char tiny[16];
    CHECK_EQ(mm40t_stock_pool_check("p.org", 1, w, "x", 0, NULL, tiny, sizeof tiny), MM40T_STOCKPOOL_BAD_URL);
    printf("%s: stockpool, %d checks, %d failed\n", fails ? "FAIL" : "ok  ", checks, fails);
    return fails ? 1 : 0;
}
