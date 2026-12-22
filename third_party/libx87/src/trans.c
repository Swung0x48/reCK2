/* trans.c -- Intel x87 constants and 128-bit Q2.126 fixed-point transcendentals
 * (fsin, fcos, fptan, fpatan, f2xm1, fyl2x, exp, and MSVC CRT asin/acos).
 */
#include "ext80_internal.h"

/* ── x87 constants (rounded by RC, independent of PC, never set INEXACT) ── */

x87_float80_t x87_ln2(x87_ctx_t ctx)
{
    const uint64_t sig = UINT64_C(0xb17217f7d1cf79ac) -
                         (uint64_t)(ctx.round == X87_ROUND_DOWN || ctx.round == X87_ROUND_TO_ZERO);
    return x87_from_bits(0x3ffeu, sig);
}

x87_float80_t x87_log2e(x87_ctx_t ctx)
{
    const uint64_t sig = UINT64_C(0xb8aa3b295c17f0bc) -
                         (uint64_t)(ctx.round == X87_ROUND_DOWN || ctx.round == X87_ROUND_TO_ZERO);
    return x87_from_bits(0x3fffu, sig);
}

x87_float80_t x87_pi(x87_ctx_t ctx)
{
    const uint64_t sig = UINT64_C(0xc90fdaa22168c235) -
                         (uint64_t)(ctx.round == X87_ROUND_DOWN || ctx.round == X87_ROUND_TO_ZERO);
    return x87_from_bits(0x4000u, sig);
}

x87_float80_t x87_l2t(x87_ctx_t ctx)
{
    const uint64_t sig = UINT64_C(0xd49a784bcd1b8afe) +
                         (uint64_t)(ctx.round == X87_ROUND_UP);
    return x87_from_bits(0x4000u, sig);
}

x87_float80_t x87_lg2(x87_ctx_t ctx)
{
    const uint64_t sig = UINT64_C(0x9a209a84fbcff799) -
                         (uint64_t)(ctx.round == X87_ROUND_DOWN || ctx.round == X87_ROUND_TO_ZERO);
    return x87_from_bits(0x3ffdu, sig);
}

/* ── Exact Q2.126 fixed-point tables ────────────────────────────────────── */

static const x87_u128_t Q126_ONE        = U128_INIT(0x4000000000000000, 0x0000000000000000);
static const x87_u128_t Q126_TWO        = U128_INIT(0x8000000000000000, 0x0000000000000000);
static const x87_u128_t Q126_PI_HALF    = U128_INIT(0x6487ed5110b4611a, 0x62633145c06e0e69);
static const x87_u128_t Q126_PI         = U128_INIT(0xc90fdaa22168c234, 0xc4c6628b80dc1cd1);
static const x87_u128_t Q126_PI_OVER_128 = U128_INIT(0x01921fb54442d184, 0x69898cc51701b83a);
static const x87_u128_t Q126_LN2        = U128_INIT(0x2c5c85fdf473de6a, 0xf278ece600fcbdac);
static const x87_u128_t Q126_LOG2E      = U128_INIT(0x5c551d94ae0bf85d, 0xdf43ff68348e9f44);

static const x87_u128_t Q126_INV_FACT_2 = U128_INIT(0x2000000000000000, 0x0000000000000000);
static const x87_u128_t Q126_INV_FACT_3 = U128_INIT(0x0aaaaaaaaaaaaaaa, 0xaaaaaaaaaaaaaaab);
static const x87_u128_t Q126_INV_FACT_4 = U128_INIT(0x02aaaaaaaaaaaaaa, 0xaaaaaaaaaaaaaaab);

static const x87_u128_t Q126_INV_ODD_3  = U128_INIT(0x1555555555555555, 0x5555555555555555);
static const x87_u128_t Q126_INV_ODD_5  = U128_INIT(0x0ccccccccccccccc, 0xcccccccccccccccd);

/* Scaled Q0.64 polynomial tail constants: C_INV_FACT_k_Ss = round(2^(64+s) / k!). */
#define C_INV_FACT_4_S4   UINT64_C(0xaaaaaaaaaaaaaaab)
#define C_INV_FACT_5_S6   UINT64_C(0x8888888888888889)
#define C_INV_FACT_6_S9   UINT64_C(0xb60b60b60b60b60b)
#define C_INV_FACT_7_S12  UINT64_C(0xd00d00d00d00d00d)
#define C_INV_FACT_8_S15  UINT64_C(0xd00d00d00d00d00d)
#define C_INV_FACT_9_S18  UINT64_C(0xb8ef1d2ab6399c7d)
#define C_INV_FACT_10_S21 UINT64_C(0x93f27dbbc4fae397)
#define C_INV_FACT_11_S25 UINT64_C(0xd7322b3faa271c7f)
#define C_INV_FACT_12_S28 UINT64_C(0x8f76c77fc6c4bdaa)
#define C_INV_FACT_13_S32 UINT64_C(0xb092309d43684be5)

/* Scaled Q0.64 odd reciprocals: round(4 * 2^64 / k) for k = 7..21. */
#define C_INV_ODD_7_S2    UINT64_C(0x9249249249249249)
#define C_INV_ODD_9_S2    UINT64_C(0x71c71c71c71c71c7)
#define C_INV_ODD_11_S2   UINT64_C(0x5d1745d1745d1746)
#define C_INV_ODD_13_S2   UINT64_C(0x4ec4ec4ec4ec4ec5)
#define C_INV_ODD_15_S2   UINT64_C(0x4444444444444444)
#define C_INV_ODD_17_S2   UINT64_C(0x3c3c3c3c3c3c3c3c)
#define C_INV_ODD_19_S2   UINT64_C(0x35e50d79435e50d8)
#define C_INV_ODD_21_S2   UINT64_C(0x30c30c30c30c30c3)

/* round((2 / pi) * 2^64) == round((128 / pi) * 2^58). */
#define C_2_OVER_PI_Q64   UINT64_C(0xa2f9836e4e44152a)

/* 65-entry sin(k * pi / 128) for k = 0..64 (cos(k * pi / 128) = Q126_SIN64_TAB[64 - k]). */
static const x87_u128_t Q126_SIN64_TAB[65] = {
    U128_INIT(0x0000000000000000, 0x0000000000000000),
    U128_INIT(0x0192155f7a3667df, 0x938a73db97fb419e),
    U128_INIT(0x0323ecbe21bb027c, 0xdda85e552cadf146),
    U128_INIT(0x04b54824b3867d73, 0x2fbbaba04a69e1ae),
    U128_INIT(0x0645e9af0a6d0af8, 0x7639cb644a5dfb9c),
    U128_INIT(0x07d59395aa5cc38d, 0x1382394d72b6bc52),
    U128_INIT(0x0964083747309d11, 0x3000a89a11e07c20),
    U128_INIT(0x0af10a22459fe32a, 0x63feef3bb58b1f11),
    U128_INIT(0x0c7c5c1e34d3055b, 0x25cc8c00e4fccd85),
    U128_INIT(0x0e05c1353f27b17e, 0x50ebc61ade6ca83d),
    U128_INIT(0x0f8cfcbd90af8d57, 0xa4221dc4ba772599),
    U128_INIT(0x1111d262b1f67760, 0x93082adeaa668861),
    U128_INIT(0x1294062ed59f05a8, 0xb5c974ee7b4d7eea),
    U128_INIT(0x14135c9417660143, 0x25f12be894607981),
    U128_INIT(0x158f9a75ab1fdcfe, 0x1023f2a7309dff08),
    U128_INIT(0x17088530fa459eae, 0xd3987de6ce8dbc77),
    U128_INIT(0x187de2a6aea962d1, 0xa6245854b3dfbb87),
    U128_INIT(0x19ef7943a8ed8a2d, 0xb5025217b755ac5d),
    U128_INIT(0x1b5d1009e15cc02b, 0x66c5972e8305c606),
    U128_INIT(0x1cc66e9931c45e16, 0x850e59c37f8f5a3a),
    U128_INIT(0x1e2b5d3806f63b1e, 0x0d891d3c684161e4),
    U128_INIT(0x1f8ba4dbf89ab9fb, 0x44f80f922252171a),
    U128_INIT(0x20e70f3245ffdb2d, 0x2ff5e5c5fca202b0),
    U128_INIT(0x223d66a836964508, 0x6e24b2a0d8763213),
    U128_INIT(0x238e76735cd190d9, 0x2ee933fb2ffd521a),
    U128_INIT(0x24da0a99ba25bd51, 0x2c5e0864479c705c),
    U128_INIT(0x261feff9c2e069c2, 0x0673b2116b21e972),
    U128_INIT(0x275ff45240a17278, 0xf8978e55258e2b9a),
    U128_INIT(0x2899e64a123bac30, 0x0ed459fb8d6688d3),
    U128_INIT(0x29cd9577c7cbd227, 0x8527db9d664d1a29),
    U128_INIT(0x2afad26919d93f45, 0x46fb36a022706a53),
    U128_INIT(0x2c216eaa3a59bdb6, 0xb932b40357252f34),
    U128_INIT(0x2d413cccfe779921, 0x165f626cdd52afa8),
    U128_INIT(0x2e5a106fdfff2c86, 0xa77878ec8ae2fd37),
    U128_INIT(0x2f6bbe44d55f5dbc, 0x2b214c83d4a35b57),
    U128_INIT(0x30761c17ff2edba4, 0x2f7c1c572e2c82f6),
    U128_INIT(0x317900d62a2e8169, 0xd0f689766499cc9b),
    U128_INIT(0x3274449324c7f69e, 0xa0cd4906f85a4c89),
    U128_INIT(0x3367c08fe70e8167, 0x88ebcc76dc5e692a),
    U128_INIT(0x34534f408c4f03bb, 0x5d13fa883a2afbe4),
    U128_INIT(0x3536cc521d434606, 0x7d8c3a2db6b20f9a),
    U128_INIT(0x361214b02a03ff36, 0xc92e7f80198d5d29),
    U128_INIT(0x36e5068a32dc7b21, 0xcb066d8c94f690ff),
    U128_INIT(0x37af8158df2a533e, 0xd2c66a9c7fb0eb9b),
    U128_INIT(0x387165e3017b61a4, 0x7d3a2a0dcbe31604),
    U128_INIT(0x392a96426823e9ed, 0x0489e16b99fd5457),
    U128_INIT(0x39daf5e8798ee5e1, 0x84944a54a7522a4c),
    U128_INIT(0x3a8269a29b927358, 0x856b516d286d7a09),
    U128_INIT(0x3b20d79e651a8c51, 0x5f98408c6b075860),
    U128_INIT(0x3bb6276d998478c1, 0xe1be3083ed992c07),
    U128_INIT(0x3c424209ed0dc97f, 0x59c49f6cd6ca1cc5),
    U128_INIT(0x3cc511d891c223dd, 0x29521af7115755a9),
    U128_INIT(0x3d3e82ad8c5bb4bb, 0x058f171fc0edc631),
    U128_INIT(0x3dae81ced092c67a, 0x0b1e47d67307ff09),
    U128_INIT(0x3e14fdf72461ae54, 0xb1eb71ad2622246f),
    U128_INIT(0x3e71e758c9cb118a, 0x11412b823466ca60),
    U128_INIT(0x3ec52f9feeb96055, 0x885ca8d87f4a9c8c),
    U128_INIT(0x3f0ec9f4e297526a, 0xc959de3ff2d705da),
    U128_INIT(0x3f4eaafe114a2d42, 0xfab9af6547076aef),
    U128_INIT(0x3f84c8e1c33fa68f, 0x64334765676d9d3c),
    U128_INIT(0x3fb11b47a24a4b3c, 0x104e43bf71c9ba7c),
    U128_INIT(0x3fd39b5a0310742a, 0x43d9a18cfc6ae162),
    U128_INIT(0x3fec43c6f2dafbc7, 0x5087a3b6abd6514f),
    U128_INIT(0x3ffb10c1099a1976, 0x5595d548d9a585cd),
    U128_INIT(0x4000000000000000, 0x0000000000000000)
};

/* 33-entry atan(k / 32) for k = 0..32. */
static const x87_u128_t Q126_ATAN32_TAB[33] = {
    U128_INIT(0x0000000000000000, 0x0000000000000000),
    U128_INIT(0x01ffd55bba97624a, 0x84ef3aeedbb518c4),
    U128_INIT(0x03feab76e59fbd38, 0xdb2c9e4b7038b835),
    U128_INIT(0x05fb860980bc43a3, 0x049ab3f3c267c1b4),
    U128_INIT(0x07f56ea6ab0bdb71, 0x9644bcc4f9f44478),
    U128_INIT(0x09eb77746331362c, 0x347619d250360fe8),
    U128_INIT(0x0bdcbda5e72d8113, 0x47b0b4f881c9c748),
    U128_INIT(0x0dc86ba949305102, 0x2f621a5c1cb552f0),
    U128_INIT(0x0fadbafc96406eb1, 0x56dc79ef5f7a217e),
    U128_INIT(0x118bf5a30bf17826, 0x1948e91637f10532),
    U128_INIT(0x1362773707ebcbcd, 0x38b576931a4f5e65),
    U128_INIT(0x1530ad9951cd49db, 0x5336feef7efb3d18),
    U128_INIT(0x16f61941e4def08e, 0x715464245b9fc890),
    U128_INIT(0x18b24d394a1b256d, 0xb42e8dd23ea1451c),
    U128_INIT(0x1a64eec3cc23fcb6, 0xc84f92bd2003ce27),
    U128_INIT(0x1c0db4c94ec9ef8c, 0xf8c63db2cf319700),
    U128_INIT(0x1dac670561bb4f68, 0xadfc88bd978751a0),
    U128_INIT(0x1f40dd0b541417cb, 0x8cda478fabb91d98),
    U128_INIT(0x20cafd29b6619f8a, 0x92da8272d8694570),
    U128_INIT(0x224abb37f7a551ed, 0x42511e3f11cad2bf),
    U128_INIT(0x23c01757bdfd67e6, 0xd720d78599710dd2),
    U128_INIT(0x252b1cb2611c61bd, 0x86313ce4fde28cbe),
    U128_INIT(0x268be0399c6f7688, 0x1089be388813fcef),
    U128_INIT(0x27e27f713d2de87b, 0x3e2d249913c1c078),
    U128_INIT(0x292f1f464d3dc249, 0x066a1fca915f6b28),
    U128_INIT(0x2a71eaf7120c3d72, 0x245aa12d6f9e4cfd),
    U128_INIT(0x2bab130e2d363020, 0x051c978bcf9481c3),
    U128_INIT(0x2cdacc7247c10da4, 0x5640505d1118be4e),
    U128_INIT(0x2e014f8af08c679c, 0xf2cb69548429110f),
    U128_INIT(0x2f1ed77aba62bca0, 0x35044c01ba03eca4),
    U128_INIT(0x3033a16e2b149990, 0x227758b11ba4be89),
    U128_INIT(0x313febfeafe3ef55, 0x232d0f442f278088),
    U128_INIT(0x3243f6a8885a308d, 0x313198a2e0370734)
};

/* 33-entry log2((32 + k) / 32) for k = 0..32. */
static const x87_u128_t Q126_LOG2_32_TAB[33] = {
    U128_INIT(0x0000000000000000, 0x0000000000000000),
    U128_INIT(0x02d75a6eb1dfb0e6, 0x26c0de12d6f82124),
    U128_INIT(0x0598fdbeb244c59f, 0x3314e0985115d6b1),
    U128_INIT(0x08462c466d3cf1cb, 0x13de37e852a9455f),
    U128_INIT(0x0ae00d1cfdeb43cf, 0xd00589050345d6e9),
    U128_INIT(0x0d67af16da7649f7, 0xf08f65e00c1b1a5b),
    U128_INIT(0x0fde0b5c81340511, 0xd46ccc53c2779af9),
    U128_INIT(0x124407ab0e073982, 0x45b94ba44c03bfbc),
    U128_INIT(0x149a784bcd1b8afe, 0x492bf6ff4dafdb4d),
    U128_INIT(0x16e221cd9d0cde57, 0x8d520b44f703c443),
    U128_INIT(0x191bba891f1708b4, 0xb2b5056b869c5586),
    U128_INIT(0x1b47ebf73882a0a4, 0x146ef8fd8a278eae),
    U128_INIT(0x1d6753e032ea0efe, 0x3ebe1990555535b0),
    U128_INIT(0x1f7a8568cb06cece, 0x1931800450f5b235),
    U128_INIT(0x21820a01ac754cb1, 0x04aea536c4bbc2aa),
    U128_INIT(0x237e623d2ba01bc7, 0x6a2753b99b0dc039),
    U128_INIT(0x2570068e7ef5a1e7, 0xe802c48281a2eb74),
    U128_INIT(0x275767f54042cd99, 0x956481d209f2d424),
    U128_INIT(0x2934f0979a3715fc, 0x9257edfe9b5fb69a),
    U128_INIT(0x2b09044d313a6787, 0x1b17a51ad2b8c225),
    U128_INIT(0x2cd4011c8f11979a, 0x5db68721ca60d448),
    U128_INIT(0x2e963fac9c0ea78d, 0xcaf07fa2a1923a7b),
    U128_INIT(0x305013ab7ce0e5b7, 0xb8084d8784e8c25d),
    U128_INIT(0x3201cc2c000599fc, 0x87ea108fa30510fd),
    U128_INIT(0x33abb3faa02166cc, 0xcab240e904f96a12),
    U128_INIT(0x354e11eb0029a6f9, 0xbc6f90d6441a866d),
    U128_INIT(0x36e9291eaa65b496, 0x96e2866c718dd9c8),
    U128_INIT(0x387d3945c340aa66, 0xd3169c936f60603e),
    U128_INIT(0x3a0a7eda4c112ce6, 0x312ebb81cf52c6c1),
    U128_INIT(0x3b9133567fead8bc, 0xce7575a886318ce8),
    U128_INIT(0x3d118d66c4d4e554, 0x43478fe03ef1c515),
    U128_INIT(0x3e8bc1179e0caa9c, 0x9ab7c9ee083f40fa),
    U128_INIT(0x4000000000000000, 0x0000000000000000)
};

/* 65-entry 2^((k - 32) / 32) for k = 0..64 (covers [-1, +1] in 1/32 steps). */
static const x87_u128_t Q126_EXP2_TAB[65] = {
    U128_INIT(0x2000000000000000, 0x0000000000000000),
    U128_INIT(0x20b361a62b0ae875, 0xcf8a91d6d1948300),
    U128_INIT(0x216ab0d9f3121ec5, 0x317256e30855306d),
    U128_INIT(0x222603a024b6a149, 0xd77e35db26319d59),
    U128_INIT(0x22e57078faa2f5b9, 0xbef918a1d6294f24),
    U128_INIT(0x23a90e62d17354f0, 0x0b70051321e0f531),
    U128_INIT(0x2470f4dceac470cd, 0x83f5b6382b96b276),
    U128_INIT(0x253d3bea3fbdc258, 0x4ba2beb449547795),
    U128_INIT(0x260dfc14636e2a5b, 0xd1ab48c60b90bdbe),
    U128_INIT(0x26e34e6e7553954e, 0x28aa05e8a8f30fc8),
    U128_INIT(0x27bd4c982468446b, 0x682447c27aee7f74),
    U128_INIT(0x289c10c0c3125a06, 0x26de813be033f7aa),
    U128_INIT(0x297fb5aa6c544e3a, 0x872f5fd885c41c07),
    U128_INIT(0x2a6856ad3a9f03be, 0x1507893b0d4c7e9d),
    U128_INIT(0x2b560fba90a852b1, 0x92602a323d668bb1),
    U128_INIT(0x2c48fd6074ab0963, 0xe1f40dfa5b485764),
    U128_INIT(0x2d413cccfe779921, 0x165f626cdd52afa8),
    U128_INIT(0x2e3eebd1d8bee7ba, 0x46e1e5de159ad968),
    U128_INIT(0x2f4228e7d6030daf, 0xaa2047ed9b43ebdf),
    U128_INIT(0x304b1332999c2515, 0x9f115f56694021ed),
    U128_INIT(0x3159ca845541b6b7, 0x4f8ab432593767ce),
    U128_INIT(0x326e6f619b8bc9e8, 0xa0387e4a81445a60),
    U128_INIT(0x3389230547e12038, 0xf88d60e3e57cb1bb),
    U128_INIT(0x34aa07647c4ab916, 0x84892395f0f7900a),
    U128_INIT(0x35d13f32b5a75abd, 0x0e69a2ee640b4ff8),
    U128_INIT(0x36feede5f6bc8dd5, 0x4f610356a78a6a99),
    U128_INIT(0x383337bb0aa53844, 0x419625412374ccf3),
    U128_INIT(0x396e41b9df20d22a, 0x0797a3d293b6ec3b),
    U128_INIT(0x3ab031b9f7490e4b, 0xb40b5d6cdc1b953f),
    U128_INIT(0x3bf92e66f736bd72, 0xd195873da5236e45),
    U128_INIT(0x3d495f454921b30b, 0x1ee7431ebb6603f1),
    U128_INIT(0x3ea0ecb6dc8a80ce, 0x9f096ec50c575ff3),
    U128_INIT(0x4000000000000000, 0x0000000000000000),
    U128_INIT(0x4166c34c5615d0eb, 0x9f1523ada3290600),
    U128_INIT(0x42d561b3e6243d8a, 0x62e4adc610aa60d9),
    U128_INIT(0x444c0740496d4293, 0xaefc6bb64c633ab1),
    U128_INIT(0x45cae0f1f545eb73, 0x7df23143ac529e48),
    U128_INIT(0x47521cc5a2e6a9e0, 0x16e00a2643c1ea63),
    U128_INIT(0x48e1e9b9d588e19b, 0x07eb6c70572d64ec),
    U128_INIT(0x4a7a77d47f7b84b0, 0x97457d6892a8ef2a),
    U128_INIT(0x4c1bf828c6dc54b7, 0xa356918c17217b7b),
    U128_INIT(0x4dc69cdceaa72a9c, 0x51540bd151e61f90),
    U128_INIT(0x4f7a993048d088d6, 0xd0488f84f5dcfee9),
    U128_INIT(0x513821818624b40c, 0x4dbd0277c067ef54),
    U128_INIT(0x52ff6b54d8a89c75, 0x0e5ebfb10b88380e),
    U128_INIT(0x54d0ad5a753e077c, 0x2a0f12761a98fd3a),
    U128_INIT(0x56ac1f752150a563, 0x24c054647acd1762),
    U128_INIT(0x5891fac0e95612c7, 0xc3e81bf4b690aec7),
    U128_INIT(0x5a827999fcef3242, 0x2cbec4d9baa55f50),
    U128_INIT(0x5c7dd7a3b17dcf74, 0x8dc3cbbc2b35b2d1),
    U128_INIT(0x5e8451cfac061b5f, 0x54408fdb3687d7bd),
    U128_INIT(0x6096266533384a2b, 0x3e22beacd28043db),
    U128_INIT(0x62b39508aa836d6e, 0x9f156864b26ecf9c),
    U128_INIT(0x64dcdec3371793d1, 0x4070fc950288b4bf),
    U128_INIT(0x6712460a8fc24071, 0xf11ac1c7caf96377),
    U128_INIT(0x69540ec8f895722d, 0x0912472be1ef2014),
    U128_INIT(0x6ba27e656b4eb57a, 0x1cd345dcc8169fef),
    U128_INIT(0x6dfddbcbed791baa, 0x9ec206ad4f14d532),
    U128_INIT(0x70666f76154a7088, 0x832c4a8246e999e5),
    U128_INIT(0x72dc8373be41a454, 0x0f2f47a5276dd876),
    U128_INIT(0x75606373ee921c97, 0x6816bad9b8372a7d),
    U128_INIT(0x77f25ccdee6d7ae5, 0xa32b0e7b4a46dc89),
    U128_INIT(0x7a92be8a92436616, 0x3dce863d76cc07e2),
    U128_INIT(0x7d41d96db915019d, 0x3e12dd8a18aebfe6),
    U128_INIT(0x8000000000000000, 0x0000000000000000)
};

/* ── Q2.126 / Q0.64 arithmetic helpers ──────────────────────────────────── */

static inline uint64_t q64_mul(uint64_t a, uint64_t b)
{
#if defined(__SIZEOF_INT128__)
    __extension__ typedef unsigned __int128 nu128;
    return (uint64_t)(((nu128)a * (nu128)b) >> 64);
#else
    return u128_mul64(a, b).hi;
#endif
}

/* 3-mul Q2.126 product: drops a.lo * b.lo (error < 2^-123, >122 bits accurate). */
static inline x87_u128_t q126_mul(x87_u128_t a, x87_u128_t b)
{
#if defined(__SIZEOF_INT128__)
    __extension__ typedef unsigned __int128 nu128;
    const nu128 hh = (nu128)a.hi * (nu128)b.hi;
    const nu128 hl = (nu128)a.hi * (nu128)b.lo;
    const nu128 lh = (nu128)a.lo * (nu128)b.hi;

    const nu128 mid = (nu128)(uint64_t)hl + (uint64_t)lh;
    const nu128 hi = hh + (hl >> 64) + (lh >> 64) + (mid >> 64);
    const uint64_t w1 = (uint64_t)mid;
    const uint64_t w2 = (uint64_t)hi;
    const uint64_t w3 = (uint64_t)(hi >> 64);
    const nu128 res = (((nu128)((w3 << 2) | (w2 >> 62)) << 64) |
                       ((w2 << 2) | (w1 >> 62))) + ((w1 >> 61) & 1u);
    return u128_make((uint64_t)(res >> 64), (uint64_t)res);
#else
    const x87_u128_t hh = u128_mul64(a.hi, b.hi);
    const x87_u128_t hl = u128_mul64(a.hi, b.lo);
    const x87_u128_t lh = u128_mul64(a.lo, b.hi);

    uint64_t w1 = hl.lo + lh.lo;
    const uint64_t c1 = (uint64_t)(w1 < hl.lo);

    uint64_t w2 = hh.lo;
    uint64_t c2 = 0u;
    w2 += hl.hi; c2 += (w2 < hl.hi);
    w2 += lh.hi; c2 += (w2 < lh.hi);
    w2 += c1;    c2 += (w2 < c1);

    const uint64_t w3 = hh.hi + c2;
    const uint64_t r_hi = (w3 << 2) | (w2 >> 62);
    const uint64_t r_lo = (w2 << 2) | (w1 >> 62);
    const uint64_t rnd = (w1 >> 61) & 1u;
    return u128_add(u128_make(r_hi, r_lo), u128_make(0u, rnd));
#endif
}

/* 2-mul Q2.126 product when the second operand has b.lo == 0. */
static inline x87_u128_t q126_mul_hi64(x87_u128_t a, uint64_t b_hi)
{
#if defined(__SIZEOF_INT128__)
    __extension__ typedef unsigned __int128 nu128;
    const nu128 hh = (nu128)a.hi * (nu128)b_hi;
    const nu128 lh = (nu128)a.lo * (nu128)b_hi;
    const nu128 hi = hh + (lh >> 64);
    const uint64_t w1 = (uint64_t)lh;
    const uint64_t w2 = (uint64_t)hi;
    const uint64_t w3 = (uint64_t)(hi >> 64);
    const nu128 res = (((nu128)((w3 << 2) | (w2 >> 62)) << 64) |
                       ((w2 << 2) | (w1 >> 62))) + ((w1 >> 61) & 1u);
    return u128_make((uint64_t)(res >> 64), (uint64_t)res);
#else
    const x87_u128_t hh = u128_mul64(a.hi, b_hi);
    const x87_u128_t lh = u128_mul64(a.lo, b_hi);
    const uint64_t w1 = lh.lo;
    const uint64_t w2 = hh.lo + lh.hi;
    const uint64_t w3 = hh.hi + (uint64_t)(w2 < hh.lo);
    const uint64_t r_hi = (w3 << 2) | (w2 >> 62);
    const uint64_t r_lo = (w2 << 2) | (w1 >> 62);
    const uint64_t rnd = (w1 >> 61) & 1u;
    return u128_add(u128_make(r_hi, r_lo), u128_make(0u, rnd));
#endif
}

static void q126_normalize(x87_u128_t v, int *exp_out, uint64_t *hi_out, uint64_t *lo_out)
{
    int shift;
    uint64_t hi, lo;
    if (v.hi != 0u) {
        shift = x87_clz64(v.hi);
        if (shift > 0) {
            hi = (v.hi << shift) | (v.lo >> (64 - shift));
            lo = v.lo << shift;
        } else {
            hi = v.hi;
            lo = v.lo;
        }
    } else {
        const int lz = x87_clz64(v.lo);
        shift = 64 + lz;
        hi = v.lo << lz;
        lo = 0u;
    }
    *exp_out = 0x3fff + 1 - shift;
    *hi_out = hi;
    *lo_out = lo;
}

static x87_float80_t q126_to_ext80_f(x87_ctx_t ctx, uint32_t sign, x87_u128_t v, unsigned *flags)
{
    if (v.hi == 0u && v.lo == 0u) {
        return x87_from_bits((uint16_t)(sign << 15), 0u);
    }
    int exp;
    uint64_t hi, lo;
    q126_normalize(v, &exp, &hi, &lo);
    const x87_ctx_t full_ctx = x87_ctx_make(X87_PREC_64, (x87_round_t)ctx.round);
    return x87_round_pack_f(full_ctx, sign, exp, hi, lo, flags);
}

static x87_u128_t ext80_mag_to_q126(int exp_unb, uint64_t sig)
{
    const int shift = 1 - exp_unb;
    if (shift <= 0) return u128_shl(u128_make(sig, 0u), -shift);
    if (shift < 64) return u128_make(sig >> shift, sig << (64 - shift));
    if (shift < 128) return u128_make(0u, sig >> (shift - 64));
    return u128_make(0u, 0u);
}

/* Reciprocal 1 / b in Q2.126 for b in [1.0, 2.0].
 * One 64-bit division gives a Q1.31 seed. Refine with high products
 * before the full-width Newton step, without touching the host fenv. */
static inline x87_u128_t q126_recip_1_2(x87_u128_t b)
{
    const uint64_t seed = ((UINT64_C(1) << 62) / (b.hi >> 31)) << 31; /* Q2.62 */
    const uint64_t bs = q64_mul(b.hi, seed); /* Q4.60 */
    const uint64_t r0_hi = q64_mul(seed, (UINT64_C(2) << 60) - bs) << 4;
    const x87_u128_t br = q126_mul_hi64(b, r0_hi);
    const x87_u128_t two_minus_br = u128_sub(Q126_TWO, br);
    return q126_mul_hi64(two_minus_br, r0_hi);
}

/* ── Shared 66-bit Intel Pentium pi/2 range reduction ───────────────────── */

static uint64_t x87_reduce_pi_half(int e_unb, uint64_t sig, x87_u128_t *r_out, bool *r_neg_out)
{
    if (e_unb < -1 || (e_unb == -1 && sig < UINT64_C(0xc90fdaa22168c234))) {
        *r_out = ext80_mag_to_q126(e_unb, sig);
        *r_neg_out = false;
        return 0u;
    }

    const x87_u128_t P = U128_C(0x0000000000000003, 0x243f6a8885a308d3);
    const x87_u128_t X = u128_shl(u128_make(0u, sig), e_unb + 2);
    uint64_t q;
    if (e_unb < 0) {
        /* |x| in [pi/4, 1) < pi/2: exact floor(X / P) is always 0. */
        q = 0u;
    } else if (e_unb < 60) {
        /* Pure integer umulh quotient estimate (zero FP domain crossings,
         * within +/- 1 of exact floor(X / P) for all e_unb in [0..59]). */
        q = q64_mul(sig, C_2_OVER_PI_Q64) >> (63 - e_unb);
    } else {
        const uint64_t P_top = UINT64_C(0xc90fdaa22168c234);
        const uint64_t x2_hi = X.hi >> 2;
        const uint64_t x2_lo = (X.lo >> 2) | (X.hi << 62);
        uint64_t rem_tmp;
        q = (x2_hi < P_top) ? u128_div64(x2_hi, x2_lo, P_top, &rem_tmp) : UINT64_MAX;
    }

    x87_u128_t prod = u128_mul64(q, P.lo);
    prod.hi += q * 3u;
    while (u128_lt(X, prod)) {
        --q;
        prod = u128_sub(prod, P);
    }
    x87_u128_t rem = u128_sub(X, prod);
    while (u128_le(P, rem)) {
        ++q;
        rem = u128_sub(rem, P);
    }
    bool r_neg = false;
    const x87_u128_t half_P = U128_C(0x0000000000000001, 0x921fb54442d18469);
    if (u128_lt(half_P, rem)) {
        ++q;
        rem = u128_sub(P, rem);
        r_neg = true;
    }
    *r_out = u128_shl(rem, 61);
    *r_neg_out = r_neg;
    return q;
}

/* Evaluate sin(d) for |d| <= pi/256 (>100-bit relative accuracy, Estrin-parallel). */
static inline x87_u128_t q126_eval_sin_d(x87_u128_t d, x87_u128_t d2,
                                         uint64_t d2_s12, uint64_t d4_s24)
{
    const uint64_t t_hi = C_INV_FACT_9_S18 - (q64_mul(d2_s12, C_INV_FACT_11_S25) >> 19);
    const uint64_t t_lo = C_INV_FACT_5_S6  - (q64_mul(d2_s12, C_INV_FACT_7_S12) >> 18);
    const uint64_t t5 = t_lo + (q64_mul(d4_s24, t_hi) >> 36);
    const uint64_t d4_t5_s30 = q64_mul(d4_s24, t5);
    const x87_u128_t d4_t5 = u128_make(d4_t5_s30 >> 32, d4_t5_s30 << 32);
    const x87_u128_t d2_f3 = q126_mul(d2, Q126_INV_FACT_3);
    return q126_mul(d, u128_add(u128_sub(Q126_ONE, d2_f3), d4_t5));
}

/* Evaluate 1 - cos(d) for |d| <= pi/256 (>92-bit accuracy, zero 128-bit multiplies!). */
static inline x87_u128_t q126_eval_omc_d(x87_u128_t d2, uint64_t d2_s12, uint64_t d4_s24)
{
    const uint64_t c_hi = C_INV_FACT_8_S15 - (q64_mul(d2_s12, C_INV_FACT_10_S21) >> 18);
    const uint64_t c_lo = C_INV_FACT_4_S4  - (q64_mul(d2_s12, C_INV_FACT_6_S9) >> 17);
    const uint64_t t4 = c_lo + (q64_mul(d4_s24, c_hi) >> 35);
    const uint64_t d4_t4_s28 = q64_mul(d4_s24, t4);
    const x87_u128_t d4_t4 = u128_make(d4_t4_s28 >> 30, d4_t4_s28 << 34);
    const x87_u128_t half_d2 = u128_make(d2.hi >> 1, (d2.lo >> 1) | (d2.hi << 63));
    return u128_sub(half_d2, d4_t4);
}

/* Split r in [0, pi/4] as r = k * (pi / 128) +/- d with k in [0..32], |d| <= pi/256. */
static inline int q126_trig_split(x87_u128_t r, x87_u128_t *d_out, bool *d_neg_out)
{
    const int k = (int)((q64_mul(r.hi, C_2_OVER_PI_Q64) + (UINT64_C(1) << 55)) >> 56);
    if (k == 0) {
        *d_out = r;
        *d_neg_out = false;
        return 0;
    }
    const x87_u128_t lo_p = u128_mul64((uint64_t)k, Q126_PI_OVER_128.lo);
    const x87_u128_t k_step = u128_make((uint64_t)k * Q126_PI_OVER_128.hi + lo_p.hi, lo_p.lo);
    const bool d_neg = u128_lt(r, k_step);
    *d_out = d_neg ? u128_sub(k_step, r) : u128_sub(r, k_step);
    *d_neg_out = d_neg;
    return k;
}

/* ── fsin / fcos ────────────────────────────────────────────────────────── */

static x87_float80_t x87_sincos_f(x87_ctx_t ctx, x87_float80_t a, bool is_cos,
                                  bool *out_of_range, unsigned *flags)
{
    if (out_of_range) *out_of_range = false;
    if (x87_is_unsupported(a)) {
        x87_raise(flags, X87_EXC_INVALID);
        return x87_default_nan();
    }
    if (x87_is_nan(a)) return x87_quiet_nan_f(a, flags);
    if (x87_is_inf(a)) {
        x87_raise(flags, X87_EXC_INVALID);
        return x87_default_nan();
    }
    if (x87_is_zero(a)) {
        return is_cos ? x87_from_bits(0x3fffu, X87_IBIT) : a;
    }

    const uint32_t x_sign = (uint32_t)(a.se >> 15);
    int exp_n;
    uint64_t sig;
    x87_norm_finite_f(a, &exp_n, &sig, flags);
    const int e_unb = exp_n - 0x3fff;

    if (e_unb >= 63) {
        if (out_of_range) *out_of_range = true;
        return a;
    }

    x87_raise(flags, X87_EXC_INEXACT);

    if (e_unb < -33) {
        const x87_ctx_t full_ctx = x87_ctx_make(X87_PREC_64, (x87_round_t)ctx.round);
        if (is_cos) {
            return x87_round_pack_f(full_ctx, 0u, 0x3ffeu, UINT64_MAX, UINT64_MAX, flags);
        }
        uint64_t s = sig - 1u;
        int e = exp_n;
        if ((s & X87_IBIT) == 0u) {
            s = UINT64_MAX;
            --e;
        }
        return x87_round_pack_f(full_ctx, x_sign, e, s, UINT64_MAX, flags);
    }

    x87_u128_t r;
    bool r_neg = false;
    const uint64_t q = x87_reduce_pi_half(e_unb, sig, &r, &r_neg);

    const uint32_t quad = (uint32_t)(q & 3u);
    const bool eval_cos = is_cos ? ((quad & 1u) == 0u) : ((quad & 1u) != 0u);
    uint32_t out_sign;
    if (!is_cos) {
        if (quad == 0u) out_sign = x_sign ^ (uint32_t)r_neg;
        else if (quad == 1u) out_sign = x_sign;
        else if (quad == 2u) out_sign = x_sign ^ (uint32_t)r_neg ^ 1u;
        else out_sign = x_sign ^ 1u;
    } else {
        if (quad == 0u) out_sign = 0u;
        else if (quad == 1u) out_sign = (uint32_t)r_neg ^ 1u;
        else if (quad == 2u) out_sign = 1u;
        else out_sign = (uint32_t)r_neg;
    }

    if (r.hi == 0u && r.lo == 0u) {
        if (eval_cos) return x87_from_bits((uint16_t)((out_sign << 15) | 0x3fffu), X87_IBIT);
        return x87_from_bits((uint16_t)(out_sign << 15), 0u);
    }

    x87_u128_t d;
    bool d_neg = false;
    const int k = q126_trig_split(r, &d, &d_neg);
    const x87_u128_t d2 = q126_mul(d, d);
    const uint64_t d2_s12 = (d2.hi << 14) | (d2.lo >> 50);
    const uint64_t d4_s24 = q64_mul(d2_s12, d2_s12);

    x87_u128_t val;
    if (k == 0) {
        val = eval_cos ? u128_sub(Q126_ONE, q126_eval_omc_d(d2, d2_s12, d4_s24))
                       : q126_eval_sin_d(d, d2, d2_s12, d4_s24);
    } else {
        const x87_u128_t sin_d = q126_eval_sin_d(d, d2, d2_s12, d4_s24);
        const x87_u128_t omc_d = q126_eval_omc_d(d2, d2_s12, d4_s24);
        const x87_u128_t sk = Q126_SIN64_TAB[k];
        const x87_u128_t ck = Q126_SIN64_TAB[64 - k];
        if (eval_cos) {
            const x87_u128_t base = u128_sub(ck, q126_mul(ck, omc_d));
            const x87_u128_t corr = q126_mul(sk, sin_d);
            val = d_neg ? u128_add(base, corr) : u128_sub(base, corr);
        } else {
            const x87_u128_t base = u128_sub(sk, q126_mul(sk, omc_d));
            const x87_u128_t corr = q126_mul(ck, sin_d);
            val = d_neg ? u128_sub(base, corr) : u128_add(base, corr);
        }
    }
    return q126_to_ext80_f(ctx, out_sign, val, flags);
}

x87_float80_t x87_sin_f(x87_ctx_t ctx, x87_float80_t a, bool *out_of_range, unsigned *flags)
{
    return x87_sincos_f(ctx, a, false, out_of_range, flags);
}

x87_float80_t x87_cos_f(x87_ctx_t ctx, x87_float80_t a, bool *out_of_range, unsigned *flags)
{
    return x87_sincos_f(ctx, a, true, out_of_range, flags);
}

/* ── fptan ──────────────────────────────────────────────────────────────── */

x87_float80_t x87_tan_f(x87_ctx_t ctx, x87_float80_t a, bool *out_of_range, unsigned *flags)
{
    if (out_of_range) *out_of_range = false;
    if (x87_is_unsupported(a)) {
        x87_raise(flags, X87_EXC_INVALID);
        return x87_default_nan();
    }
    if (x87_is_nan(a)) return x87_quiet_nan_f(a, flags);
    if (x87_is_inf(a)) {
        x87_raise(flags, X87_EXC_INVALID);
        return x87_default_nan();
    }
    if (x87_is_zero(a)) return a;

    const uint32_t x_sign = (uint32_t)(a.se >> 15);
    int exp_n;
    uint64_t sig;
    x87_norm_finite_f(a, &exp_n, &sig, flags);
    const int e_unb = exp_n - 0x3fff;

    if (e_unb >= 63) {
        if (out_of_range) *out_of_range = true;
        return a;
    }

    x87_raise(flags, X87_EXC_INEXACT);

    if (exp_n <= 0) {
        /* True subnormal: tan(x) ~= x, result subnormal. */
        const x87_ctx_t full_ctx = x87_ctx_make(X87_PREC_64, (x87_round_t)ctx.round);
        x87_raise(flags, X87_EXC_UNDERFLOW);
        return x87_round_pack_f(full_ctx, x_sign, exp_n, sig, 1u, flags);
    }
    if (e_unb < -33) {
        /* |tan(x)| is strictly slightly greater than |x|. */
        const x87_ctx_t full_ctx = x87_ctx_make(X87_PREC_64, (x87_round_t)ctx.round);
        return x87_round_pack_f(full_ctx, x_sign, exp_n, sig, 1u, flags);
    }

    x87_u128_t r;
    bool r_neg = false;
    const uint64_t q = x87_reduce_pi_half(e_unb, sig, &r, &r_neg);
    const uint32_t odd_quad = (uint32_t)(q & 1u);
    const uint32_t out_sign = x_sign ^ (uint32_t)r_neg ^ odd_quad;

    if (r.hi == 0u && r.lo == 0u) {
        if (odd_quad) {
            x87_raise(flags, X87_EXC_DIVBYZERO);
            return x87_from_bits((uint16_t)((out_sign << 15) | 0x7fffu), X87_IBIT);
        }
        return x87_from_bits((uint16_t)(out_sign << 15), 0u);
    }

    x87_u128_t d;
    bool d_neg = false;
    const int k = q126_trig_split(r, &d, &d_neg);
    const x87_u128_t d2 = q126_mul(d, d);
    const uint64_t d2_s12 = (d2.hi << 14) | (d2.lo >> 50);
    const uint64_t d4_s24 = q64_mul(d2_s12, d2_s12);
    const x87_u128_t sin_d = q126_eval_sin_d(d, d2, d2_s12, d4_s24);
    const x87_u128_t omc_d = q126_eval_omc_d(d2, d2_s12, d4_s24);

    x87_u128_t s_val, c_val;
    if (k == 0) {
        s_val = sin_d;
        c_val = u128_sub(Q126_ONE, omc_d);
    } else {
        const x87_u128_t sk = Q126_SIN64_TAB[k];
        const x87_u128_t ck = Q126_SIN64_TAB[64 - k];
        const x87_u128_t s_base = u128_sub(sk, q126_mul(sk, omc_d));
        const x87_u128_t s_corr = q126_mul(ck, sin_d);
        const x87_u128_t c_base = u128_sub(ck, q126_mul(ck, omc_d));
        const x87_u128_t c_corr = q126_mul(sk, sin_d);
        s_val = d_neg ? u128_sub(s_base, s_corr) : u128_add(s_base, s_corr);
        c_val = d_neg ? u128_add(c_base, c_corr) : u128_sub(c_base, c_corr);
    }

    /* Normalize numerator and denominator to [1, 2) in Q2.126 and divide. */
    int num_e, den_e;
    uint64_t num_hi, num_lo, den_hi, den_lo;
    if (odd_quad) {
        q126_normalize(c_val, &num_e, &num_hi, &num_lo);
        q126_normalize(s_val, &den_e, &den_hi, &den_lo);
    } else {
        q126_normalize(s_val, &num_e, &num_hi, &num_lo);
        q126_normalize(c_val, &den_e, &den_hi, &den_lo);
    }
    const x87_u128_t q_num = u128_make(num_hi >> 1, (num_hi << 63) | (num_lo >> 1));
    const x87_u128_t q_den = u128_make(den_hi >> 1, (den_hi << 63) | (den_lo >> 1));
    const x87_u128_t quot = q126_mul(q_num, q126_recip_1_2(q_den));

    int q_e;
    uint64_t q_hi, q_lo;
    q126_normalize(quot, &q_e, &q_hi, &q_lo);
    const int final_exp = (num_e - den_e) + q_e;
    const x87_ctx_t full_ctx = x87_ctx_make(X87_PREC_64, (x87_round_t)ctx.round);
    return x87_round_pack_f(full_ctx, out_sign, final_exp, q_hi, q_lo, flags);
}

/* ── Shared odd power series for atan / atanh (u^2 < 2^-11.9) ───────────── */

static inline x87_u128_t q126_eval_atan_series(x87_u128_t u2)
{
    const uint64_t u2_s11 = (u2.hi << 13) | (u2.lo >> 51);
    const uint64_t u4_s22 = q64_mul(u2_s11, u2_s11);
    const uint64_t p1 = C_INV_ODD_7_S2  - (q64_mul(u2_s11, C_INV_ODD_9_S2) >> 11);
    const uint64_t p2 = C_INV_ODD_11_S2 - (q64_mul(u2_s11, C_INV_ODD_13_S2) >> 11);
    const uint64_t p3 = C_INV_ODD_15_S2 - (q64_mul(u2_s11, C_INV_ODD_17_S2) >> 11);
    const uint64_t p4 = C_INV_ODD_19_S2 - (q64_mul(u2_s11, C_INV_ODD_21_S2) >> 11);
    const uint64_t u8_s44 = q64_mul(u4_s22, u4_s22);
    const uint64_t q1 = p1 + (q64_mul(u4_s22, p2) >> 22);
    const uint64_t q2 = p3 + (q64_mul(u4_s22, p4) >> 22);
    const uint64_t t7 = q1 + (q64_mul(u8_s44, q2) >> 44);
    const uint64_t u2_t7_s13 = q64_mul(u2_s11, t7);
    const x87_u128_t u2_t7 = u128_make(u2_t7_s13 >> 15, u2_t7_s13 << 49);
    const x87_u128_t term5 = u128_sub(Q126_INV_ODD_5, u2_t7);
    const x87_u128_t term3 = u128_sub(Q126_INV_ODD_3, q126_mul(u2, term5));
    return u128_sub(Q126_ONE, q126_mul(u2, term3));
}

static inline x87_u128_t q126_eval_atanh_series(x87_u128_t u2)
{
    const uint64_t u2_s11 = (u2.hi << 13) | (u2.lo >> 51);
    const uint64_t u4_s22 = q64_mul(u2_s11, u2_s11);
    const uint64_t p1 = C_INV_ODD_7_S2  + (q64_mul(u2_s11, C_INV_ODD_9_S2) >> 11);
    const uint64_t p2 = C_INV_ODD_11_S2 + (q64_mul(u2_s11, C_INV_ODD_13_S2) >> 11);
    const uint64_t p3 = C_INV_ODD_15_S2 + (q64_mul(u2_s11, C_INV_ODD_17_S2) >> 11);
    const uint64_t p4 = C_INV_ODD_19_S2 + (q64_mul(u2_s11, C_INV_ODD_21_S2) >> 11);
    const uint64_t u8_s44 = q64_mul(u4_s22, u4_s22);
    const uint64_t q1 = p1 + (q64_mul(u4_s22, p2) >> 22);
    const uint64_t q2 = p3 + (q64_mul(u4_s22, p4) >> 22);
    const uint64_t t7 = q1 + (q64_mul(u8_s44, q2) >> 44);
    const uint64_t u2_t7_s13 = q64_mul(u2_s11, t7);
    const x87_u128_t u2_t7 = u128_make(u2_t7_s13 >> 15, u2_t7_s13 << 49);
    const x87_u128_t term5 = u128_add(Q126_INV_ODD_5, u2_t7);
    const x87_u128_t term3 = u128_add(Q126_INV_ODD_3, q126_mul(u2, term5));
    return u128_add(Q126_ONE, q126_mul(u2, term3));
}

/* ── fpatan ─────────────────────────────────────────────────────────────── */

x87_float80_t x87_atan2_f(x87_ctx_t ctx, x87_float80_t y, x87_float80_t x, unsigned *flags)
{
    if (x87_is_unsupported(y) || x87_is_unsupported(x)) {
        x87_raise(flags, X87_EXC_INVALID);
        return x87_default_nan();
    }
    if (x87_is_nan(y) || x87_is_nan(x)) return x87_propagate_nan_f(y, x, flags);

    const uint32_t sy = (uint32_t)(y.se >> 15);
    const uint32_t sx = (uint32_t)(x.se >> 15);
    const bool yz = x87_is_zero(y);
    const bool xz = x87_is_zero(x);
    const bool yi = x87_is_inf(y);
    const bool xi = x87_is_inf(x);

    if (yz) {
        if (!xz && !xi && x87_is_denormal(x)) x87_raise(flags, X87_EXC_DENORMAL);
        if (sx) {
            x87_raise(flags, X87_EXC_INEXACT);
            return q126_to_ext80_f(ctx, sy, Q126_PI, flags);
        }
        return x87_from_bits((uint16_t)(sy << 15), 0u);
    }
    if (xz) {
        if (!yi && x87_is_denormal(y)) x87_raise(flags, X87_EXC_DENORMAL);
        x87_raise(flags, X87_EXC_INEXACT);
        return q126_to_ext80_f(ctx, sy, Q126_PI_HALF, flags);
    }
    if (yi && xi) {
        x87_raise(flags, X87_EXC_INEXACT);
        const x87_u128_t q = sx ? u128_sub(Q126_PI, Q126_ATAN32_TAB[32]) : Q126_ATAN32_TAB[32];
        return q126_to_ext80_f(ctx, sy, q, flags);
    }
    if (yi) {
        if (x87_is_denormal(x)) x87_raise(flags, X87_EXC_DENORMAL);
        x87_raise(flags, X87_EXC_INEXACT);
        return q126_to_ext80_f(ctx, sy, Q126_PI_HALF, flags);
    }
    if (xi) {
        if (x87_is_denormal(y)) x87_raise(flags, X87_EXC_DENORMAL);
        if (sx) {
            x87_raise(flags, X87_EXC_INEXACT);
            return q126_to_ext80_f(ctx, sy, Q126_PI, flags);
        }
        return x87_from_bits((uint16_t)(sy << 15), 0u);
    }

    int ey, ex;
    uint64_t my, mx;
    x87_norm_finite_f(y, &ey, &my, flags);
    x87_norm_finite_f(x, &ex, &mx, flags);

    const bool swap = (ey > ex) || (ey == ex && my > mx);
    const int e_num = swap ? ex : ey;
    const uint64_t m_num = swap ? mx : my;
    const int e_den = swap ? ey : ex;
    const uint64_t m_den = swap ? my : mx;
    const int e_diff = e_num - e_den;

    x87_raise(flags, X87_EXC_INEXACT);

    if (e_diff < -40 && !swap && !sx) {
        const x87_ctx_t full_ctx = x87_ctx_make(X87_PREC_64, (x87_round_t)ctx.round);
        return x87_div_f(full_ctx, y, x, flags);
    }

    x87_u128_t t;
    if (e_diff < -126) {
        t = u128_make(0u, 0u);
    } else {
        const x87_u128_t q_num = u128_make(m_num >> 1, m_num << 63);
        const x87_u128_t q_den = u128_make(m_den >> 1, m_den << 63);
        const x87_u128_t inv_den = q126_recip_1_2(q_den);
        const x87_u128_t ratio = q126_mul(q_num, inv_den);
        t = u128_shr_jam(ratio, -e_diff);
    }

    const int k = (int)((t.hi + (UINT64_C(1) << 56)) >> 57);
    bool diff_neg = false;
    x87_u128_t u;
    if (k == 0) {
        u = t;
    } else {
        const x87_u128_t c = u128_make((uint64_t)k << 57, 0u);
        diff_neg = u128_lt(t, c);
        const x87_u128_t diff = diff_neg ? u128_sub(c, t) : u128_sub(t, c);
        /* c * t = (k / 32) * t = (k * t) >> 5. */
        const x87_u128_t lo_p = u128_mul64((uint64_t)k, t.lo);
        const x87_u128_t hi_p = u128_add(u128_mul64((uint64_t)k, t.hi), u128_make(0u, lo_p.hi));
        const x87_u128_t ct = u128_make((hi_p.hi << 59) | (hi_p.lo >> 5),
                                        (hi_p.lo << 59) | (lo_p.lo >> 5));
        const x87_u128_t denom = u128_add(Q126_ONE, ct);
        u = q126_mul(diff, q126_recip_1_2(denom));
    }

    const x87_u128_t u2 = q126_mul(u, u);
    const x87_u128_t atan_u = q126_mul(u, q126_eval_atan_series(u2));
    x87_u128_t res = diff_neg ? u128_sub(Q126_ATAN32_TAB[k], atan_u)
                              : u128_add(Q126_ATAN32_TAB[k], atan_u);
    if (swap) res = u128_sub(Q126_PI_HALF, res);
    if (sx) res = u128_sub(Q126_PI, res);
    return q126_to_ext80_f(ctx, sy, res, flags);
}

/* ── MSVC CRT x87 asin / acos ───────────────────────────────────────────── */

enum x87_unit_domain_e { UNIT_INSIDE, UNIT_ENDPOINT, UNIT_NAN, UNIT_OUTSIDE };

static enum x87_unit_domain_e classify_unit_domain(x87_state_t *rt, x87_float80_t a)
{
    const double rounded = x87_state_store_f64(rt, a);
    uint64_t bits;
    memcpy(&bits, &rounded, sizeof(bits));
    const uint32_t exp = (uint32_t)((bits >> 52) & 0x7ffu);
    const uint64_t frac = bits & UINT64_C(0xfffffffffffff);
    if (exp < 0x3ffu) return UNIT_INSIDE;
    if (exp == 0x3ffu && frac == 0u) return UNIT_ENDPOINT;
    if (exp == 0x7ffu && frac != 0u) return UNIT_NAN;
    return UNIT_OUTSIDE;
}

/* Use one CRT sequence for software and native execution. Classification
 * uses the rounded binary64 value, but unsupported encodings must be caught
 * first: quieting the original significand alone could produce a finite value. */
static x87_float80_t x87_crt_arc(x87_state_t *st, x87_float80_t a, bool cosine)
{
    if (x87_is_unsupported(a)) {
        x87_raise(&st->flags, X87_EXC_INVALID);
        return x87_default_nan();
    }
    x87_state_t rt = *st;
    rt.ctx = x87_ctx_make((x87_prec_t)st->ctx.prec, X87_ROUND_NEAREST);
    x87_state_clear_exceptions(&rt);
    x87_float80_t res;
    switch (classify_unit_domain(&rt, a)) {
    case UNIT_INSIDE: {
        const x87_float80_t one = x87_from_bits(0x3fffu, X87_IBIT);
        const x87_float80_t plus = x87_state_add(&rt, one, a);
        const x87_float80_t minus = x87_state_sub(&rt, one, a);
        const x87_float80_t root = x87_state_sqrt(&rt, x87_state_mul(&rt, plus, minus));
        res = cosine ? x87_state_atan2(&rt, root, a) : x87_state_atan2(&rt, a, root);
        break;
    }
    case UNIT_ENDPOINT:
        if (cosine) {
            res = (a.se & 0x8000u) ? x87_pi(rt.ctx) : x87_from_bits(0u, 0u);
        } else {
            res = x87_from_bits((uint16_t)((a.se & 0x8000u) | 0x3fffu), x87_pi(rt.ctx).sig);
        }
        break;
    case UNIT_NAN:
        x87_raise(&st->flags, x87_state_get_exceptions(&rt));
        return x87_quiet_nan_f(a, &st->flags);
    default:
        x87_raise(&st->flags, X87_EXC_INVALID | x87_state_get_exceptions(&rt));
        return x87_default_nan();
    }
    if (st->ctx.prec != X87_PREC_53 || st->ctx.round != X87_ROUND_NEAREST) {
        res = x87_state_load_f64(&rt, x87_state_store_f64(&rt, res));
    }
    x87_raise(&st->flags, x87_state_get_exceptions(&rt));
    return res;
}

x87_float80_t x87_state_asin(x87_state_t *st, x87_float80_t a)
{
    return x87_crt_arc(st, a, false);
}

x87_float80_t x87_state_acos(x87_state_t *st, x87_float80_t a)
{
    return x87_crt_arc(st, a, true);
}

/* ── f2xm1 ──────────────────────────────────────────────────────────────── */

/* Evaluate |exp(s * u) - 1| for 0 <= u <= ln(2)/64 (>95-bit relative accuracy). */
static inline x87_u128_t q126_eval_expm1_mag(x87_u128_t u, bool u_neg)
{
    const x87_u128_t u2 = q126_mul(u, u);
    const uint64_t u2_s12 = (u2.hi << 14) | (u2.lo >> 50);

    uint64_t te = C_INV_FACT_11_S25 + (q64_mul(u2_s12, C_INV_FACT_13_S32) >> 19);
    te = C_INV_FACT_9_S18 + (q64_mul(u2_s12, te) >> 19);
    te = C_INV_FACT_7_S12 + (q64_mul(u2_s12, te) >> 18);
    te = C_INV_FACT_5_S6  + (q64_mul(u2_s12, te) >> 18);
    const uint64_t u2_t5_s18 = q64_mul(u2_s12, te);
    const x87_u128_t u2_t5 = u128_make(u2_t5_s18 >> 20, u2_t5_s18 << 44);
    const x87_u128_t even = u128_add(Q126_ONE, q126_mul(u2, u128_add(Q126_INV_FACT_3, u2_t5)));

    uint64_t to = C_INV_FACT_10_S21 + (q64_mul(u2_s12, C_INV_FACT_12_S28) >> 19);
    to = C_INV_FACT_8_S15 + (q64_mul(u2_s12, to) >> 18);
    to = C_INV_FACT_6_S9  + (q64_mul(u2_s12, to) >> 18);
    const uint64_t u2_t6_s21 = q64_mul(u2_s12, to);
    const x87_u128_t u2_t6 = u128_make(u2_t6_s21 >> 23, u2_t6_s21 << 41);
    const x87_u128_t odd = u128_add(Q126_INV_FACT_2, q126_mul(u2, u128_add(Q126_INV_FACT_4, u2_t6)));

    const x87_u128_t u_odd = q126_mul(u, odd);
    const x87_u128_t acc = u_neg ? u128_sub(even, u_odd) : u128_add(even, u_odd);
    return q126_mul(u, acc);
}

x87_float80_t x87_f2xm1_f(x87_ctx_t ctx, x87_float80_t a, unsigned *flags)
{
    if (x87_is_unsupported(a)) {
        x87_raise(flags, X87_EXC_INVALID);
        return x87_default_nan();
    }
    if (x87_is_nan(a)) return x87_quiet_nan_f(a, flags);
    if (x87_is_zero(a)) return a;
    const uint32_t sign = (uint32_t)(a.se >> 15);
    if (x87_is_inf(a)) {
        return sign ? x87_from_bits(0xbfffu, X87_IBIT) : a;
    }

    int exp_n;
    uint64_t sig;
    x87_norm_finite_f(a, &exp_n, &sig, flags);
    const int e_unb = exp_n - 0x3fff;

    if (e_unb == 0 && sig == X87_IBIT) {
        return sign ? x87_from_bits(0xbffeu, X87_IBIT)
                    : x87_from_bits(0x3fffu, X87_IBIT);
    }

    x87_raise(flags, X87_EXC_INEXACT);

    if (e_unb < -40) {
        /* Small |a| < 2^-40: compute a*ln(2)*(1 + a*ln(2)/2) in normalized Q2.126
         * so full 64-bit significand precision is preserved down to subnormals. */
        const x87_u128_t a_norm = u128_make(sig >> 1, sig << 63);
        const x87_u128_t u_norm = q126_mul(a_norm, Q126_LN2);
        const x87_u128_t half_u = u128_shr_jam(u_norm, 1 - e_unb);
        const x87_u128_t factor = sign ? u128_sub(Q126_ONE, half_u) : u128_add(Q126_ONE, half_u);
        const x87_u128_t prod = q126_mul(u_norm, factor);
        int p_exp;
        uint64_t p_hi, p_lo;
        q126_normalize(prod, &p_exp, &p_hi, &p_lo);
        const x87_ctx_t full_ctx = x87_ctx_make(X87_PREC_64, (x87_round_t)ctx.round);
        return x87_round_pack_f(full_ctx, sign, p_exp + e_unb, p_hi, p_lo, flags);
    }

    const x87_u128_t ax = ext80_mag_to_q126(e_unb, sig);
    int k_mag = (int)((ax.hi + (UINT64_C(1) << 56)) >> 57);
    if (X87_UNLIKELY(k_mag > 32)) k_mag = 32;

    if (k_mag == 0) {
        /* |a| <= 1/64: evaluate 2^a - 1 directly to avoid cancellation near 0. */
        const x87_u128_t u = q126_mul(ax, Q126_LN2);
        const x87_u128_t mag = q126_eval_expm1_mag(u, sign != 0u);
        return q126_to_ext80_f(ctx, sign, mag, flags);
    }

    const x87_u128_t c_mag = u128_make((uint64_t)k_mag << 57, 0u);
    const bool d_neg = u128_lt(ax, c_mag);
    const x87_u128_t d_mag = d_neg ? u128_sub(c_mag, ax) : u128_sub(ax, c_mag);
    const int k_idx = sign ? (32 - k_mag) : (32 + k_mag);
    x87_u128_t exp2_a = Q126_EXP2_TAB[k_idx];

    if (d_mag.hi != 0u || d_mag.lo != 0u) {
        const bool d_sign = (sign != 0u) != d_neg;
        const x87_u128_t u = q126_mul(d_mag, Q126_LN2);
        const x87_u128_t e_mag = q126_eval_expm1_mag(u, d_sign);
        const x87_u128_t corr = q126_mul(exp2_a, e_mag);
        exp2_a = d_sign ? u128_sub(exp2_a, corr) : u128_add(exp2_a, corr);
    }

    const x87_u128_t mag = sign ? u128_sub(Q126_ONE, exp2_a) : u128_sub(exp2_a, Q126_ONE);
    return q126_to_ext80_f(ctx, sign, mag, flags);
}

/* ── fyl2x: y * log2(x) ─────────────────────────────────────────────────── */

/* Multiply normalized 128-bit (z_hi:z_lo, bit 127 = 1) by normalized 64-bit
 * y_sig (bit 63 = 1), returning normalized (sig, rest) and exponent carry 0/1. */
static int mul_norm128_by_norm64(uint64_t z_hi, uint64_t z_lo, uint64_t y_sig,
                                 uint64_t *sig_out, uint64_t *rest_out)
{
    const x87_u128_t p_hi = u128_mul64(z_hi, y_sig);
    const x87_u128_t p_lo = u128_mul64(z_lo, y_sig);
    const uint64_t mid_lo = p_hi.lo + p_lo.hi;
    const uint64_t carry_mid = (uint64_t)(mid_lo < p_hi.lo);
    const uint64_t top = p_hi.hi + carry_mid;
    const uint64_t sticky = (uint64_t)(p_lo.lo != 0u);
    if ((top & X87_IBIT) != 0u) {
        *sig_out = top;
        *rest_out = mid_lo | sticky;
        return 1;
    }
    *sig_out = (top << 1) | (mid_lo >> 63);
    *rest_out = (mid_lo << 1) | sticky;
    return 0;
}

x87_float80_t x87_fyl2x_f(x87_ctx_t ctx, x87_float80_t x, x87_float80_t y, unsigned *flags)
{
    if (x87_is_unsupported(x) || x87_is_unsupported(y)) {
        x87_raise(flags, X87_EXC_INVALID);
        return x87_default_nan();
    }
    if (x87_is_nan(x) || x87_is_nan(y)) {
        return x87_propagate_nan_f(x, y, flags);
    }

    const uint32_t sx = (uint32_t)(x.se >> 15);
    const uint32_t sy = (uint32_t)(y.se >> 15);
    const uint32_t neg_sy = sy ^ 1u;
    const bool x_zero = x87_is_zero(x);
    const bool y_zero = x87_is_zero(y);
    const bool x_inf = x87_is_inf(x);
    const bool y_inf = x87_is_inf(y);

    if (x_inf) {
        if (sx) {
            x87_raise(flags, X87_EXC_INVALID);
            return x87_default_nan();
        }
        if (y_zero) {
            x87_raise(flags, X87_EXC_INVALID);
            return x87_default_nan();
        }
        if (!y_inf && x87_is_denormal(y)) x87_raise(flags, X87_EXC_DENORMAL);
        return x87_from_bits((uint16_t)((sy << 15) | 0x7fffu), X87_IBIT);
    }
    if (y_inf) {
        if (sx && !x_zero) {
            x87_raise(flags, X87_EXC_INVALID);
            return x87_default_nan();
        }
        if (x87_is_denormal(x)) x87_raise(flags, X87_EXC_DENORMAL);
        if ((x.se & 0x7fffu) == 0x3fffu && x.sig == X87_IBIT) {
            x87_raise(flags, X87_EXC_INVALID);
            return x87_default_nan();
        }
        const uint32_t inf_sign = ((x.se & 0x7fffu) < 0x3fffu) ? neg_sy : sy;
        return x87_from_bits((uint16_t)((inf_sign << 15) | 0x7fffu), X87_IBIT);
    }
    if (x_zero) {
        if (y_zero) {
            x87_raise(flags, X87_EXC_INVALID);
            return x87_default_nan();
        }
        x87_raise(flags, X87_EXC_DIVBYZERO);
        return x87_from_bits((uint16_t)((neg_sy << 15) | 0x7fffu), X87_IBIT);
    }
    if (sx) {
        x87_raise(flags, X87_EXC_INVALID);
        return x87_default_nan();
    }

    int ex, ey;
    uint64_t mx, my;
    x87_norm_finite_f(x, &ex, &mx, flags);

    if (y_zero) {
        const uint32_t z_sign = (ex < 0x3fff) ? neg_sy : sy;
        return x87_from_bits((uint16_t)(z_sign << 15), 0u);
    }

    x87_norm_finite_f(y, &ey, &my, flags);

    if (ex == 0x3fff && mx == X87_IBIT) {
        return x87_from_bits((uint16_t)(sy << 15), 0u);
    }

    x87_raise(flags, X87_EXC_INEXACT);

    const int n_exp = ex - 0x3fff;
    uint32_t log_sign = 0u;
    int log_exp_biased = 0;
    uint64_t log_hi = 0u, log_lo = 0u;

    /* Near x == 1 (31/32 < x < 33/32): avoid catastrophic cancellation by
     * computing (x - 1) / (x + 1) with normalized exponent tracking (|u| < 1/63). */
    const bool near_one_hi = (n_exp == 0 && (mx - X87_IBIT) < (UINT64_C(1) << 58));
    const bool near_one_lo = (n_exp == -1 && mx > UINT64_C(0xf800000000000000));
    if (near_one_hi || near_one_lo) {
        uint64_t d_raw;
        int d_exp_unb;
        x87_u128_t sum_q126;
        int sum_exp_adj;
        if (near_one_hi) {
            log_sign = 0u;
            d_raw = mx - X87_IBIT;
            const int lz = x87_clz64(d_raw);
            d_raw <<= lz;
            d_exp_unb = -lz;
            const uint64_t x_plus_1_half = (UINT64_C(1) << 62) | ((mx - X87_IBIT) >> 2);
            sum_q126 = u128_make(x_plus_1_half, (mx - X87_IBIT) << 62);
            sum_exp_adj = -1;
        } else {
            log_sign = 1u;
            d_raw = (uint64_t)(0u - mx);
            const int lz = x87_clz64(d_raw);
            d_raw <<= lz;
            d_exp_unb = -1 - lz;
            sum_q126 = u128_make((UINT64_C(1) << 62) + (mx >> 2), mx << 62);
            sum_exp_adj = 0;
        }
        const x87_u128_t d_q126 = u128_make(d_raw >> 1, d_raw << 63);
        const x87_u128_t u_scaled = q126_mul(d_q126, q126_recip_1_2(sum_q126));
        const int u_shift = -(d_exp_unb + sum_exp_adj);

        x87_u128_t series = Q126_ONE;
        if (u_shift < 64) {
            const x87_u128_t u_sq_raw = q126_mul(u_scaled, u_scaled);
            const x87_u128_t u2 = u128_shr_jam(u_sq_raw, 2 * u_shift);
            if (u2.hi != 0u || u2.lo != 0u) {
                series = q126_eval_atanh_series(u2);
            }
        }
        const x87_u128_t p1 = q126_mul(u_scaled, series);
        const x87_u128_t p2 = q126_mul(p1, Q126_LOG2E);
        int p2_exp;
        q126_normalize(p2, &p2_exp, &log_hi, &log_lo);
        log_exp_biased = p2_exp + 1 - u_shift;
    } else {
        /* General path: x = 2^n_exp * m, m in [1, 2). */
        const x87_u128_t m = u128_make(mx >> 1, mx << 63);
        /* k = round((m - 1) * 32) in [0..32], c = 1 + k / 32. */
        const uint64_t m_frac = m.hi - Q126_ONE.hi;
        const int k = (int)((m_frac + (UINT64_C(1) << 56)) >> 57);
        const x87_u128_t c = u128_make(Q126_ONE.hi + ((uint64_t)k << 57), 0u);
        const bool m_lt_c = u128_lt(m, c);
        const x87_u128_t diff = m_lt_c ? u128_sub(c, m) : u128_sub(m, c);
        const x87_u128_t sum_mc = u128_add(m, c);
        const x87_u128_t half_sum = u128_make(sum_mc.hi >> 1, (sum_mc.lo >> 1) | (sum_mc.hi << 63));
        const x87_u128_t half_diff = u128_make(diff.hi >> 1, (diff.lo >> 1) | (diff.hi << 63));
        const x87_u128_t u = q126_mul(half_diff, q126_recip_1_2(half_sum)); /* <= 1/128 */
        const x87_u128_t u2 = q126_mul(u, u);
        const x87_u128_t acc = q126_eval_atanh_series(u2);
        const x87_u128_t delta_half = q126_mul(q126_mul(u, acc), Q126_LOG2E);
        const x87_u128_t delta = u128_shl(delta_half, 1);

        const x87_u128_t log2_m = m_lt_c ? u128_sub(Q126_LOG2_32_TAB[k], delta)
                                         : u128_add(Q126_LOG2_32_TAB[k], delta);

        uint64_t int_part;
        x87_u128_t frac_q126;
        if (n_exp >= 0) {
            log_sign = 0u;
            int_part = (uint64_t)n_exp + (log2_m.hi >> 62);
            frac_q126 = u128_make(log2_m.hi & (Q126_ONE.hi - 1u), log2_m.lo);
        } else {
            log_sign = 1u;
            const uint64_t abs_n = (uint64_t)(-n_exp);
            if (log2_m.hi == 0u && log2_m.lo == 0u) {
                int_part = abs_n;
                frac_q126 = u128_make(0u, 0u);
            } else if (u128_le(Q126_ONE, log2_m)) {
                int_part = abs_n - 1u;
                frac_q126 = u128_make(0u, 0u);
            } else {
                int_part = abs_n - 1u;
                frac_q126 = u128_sub(Q126_ONE, log2_m);
            }
        }

        if (int_part == 0u) {
            q126_normalize(frac_q126, &log_exp_biased, &log_hi, &log_lo);
        } else {
            const int lz = x87_clz64(int_part);
            const int int_bits = 64 - lz;
            log_exp_biased = 0x3fff + (int_bits - 1);
            const x87_u128_t f_aligned = u128_shl(frac_q126, 2);
            const x87_u128_t f_shifted = u128_shr_jam(f_aligned, int_bits);
            log_hi = (int_part << lz) | f_shifted.hi;
            log_lo = f_shifted.lo;
        }
    }

    uint64_t prod_sig, prod_rest;
    const int carry = mul_norm128_by_norm64(log_hi, log_lo, my, &prod_sig, &prod_rest);
    const int final_exp = log_exp_biased + ey - 0x3fff + carry;
    const uint32_t final_sign = log_sign ^ sy;
    const x87_ctx_t full_ctx = x87_ctx_make(X87_PREC_64, (x87_round_t)ctx.round);
    return x87_round_pack_f(full_ctx, final_sign, final_exp, prod_sig, prod_rest, flags);
}

/* ── exp ────────────────────────────────────────────────────────────────── */

x87_float80_t x87_state_exp(x87_state_t *st, x87_float80_t a)
{
    if (x87_is_unsupported(a)) {
        x87_raise(&st->flags, X87_EXC_INVALID);
        return x87_default_nan();
    }
    if (x87_is_nan(a)) return x87_quiet_nan_f(a, &st->flags);
    const bool negative = (a.se & 0x8000u) != 0u;
    if (x87_is_inf(a)) return negative ? x87_from_bits(0u, 0u) : a;

    /* At |x| >= 2^14, exp(x) is beyond either end of the ext80 range,
     * even allowing for subnormals. Round as FSCALE would, without first
     * overflowing x * log2(e) and then subtracting infinities. */
    if ((a.se & 0x7fffu) >= 0x3fffu + 14u) {
        const x87_ctx_t full = x87_ctx_make(X87_PREC_64, (x87_round_t)st->ctx.round);
        return x87_round_pack_f(full, 0u, negative ? -100 : 0x7fff, X87_IBIT, 0u, &st->flags);
    }
    const x87_float80_t t = x87_state_mul(st, a, x87_state_log2e(st));
    const x87_float80_t k = x87_state_round_int(st, t);
    const x87_float80_t frac = x87_state_sub(st, t, k);
    const x87_float80_t one = x87_from_bits(0x3fffu, X87_IBIT);
    const x87_float80_t y = x87_state_add(st, x87_state_f2xm1(st, frac), one);
    return x87_state_scale(st, y, k);
}

/* ── Public stateless wrappers ──────────────────────────────────────────── */

x87_float80_t x87_sin_ex(x87_ctx_t ctx, x87_float80_t a, bool *out_of_range)
{
    return x87_sin_f(ctx, a, out_of_range, NULL);
}

x87_float80_t x87_cos_ex(x87_ctx_t ctx, x87_float80_t a, bool *out_of_range)
{
    return x87_cos_f(ctx, a, out_of_range, NULL);
}

x87_float80_t x87_tan_ex(x87_ctx_t ctx, x87_float80_t a, bool *out_of_range)
{
    return x87_tan_f(ctx, a, out_of_range, NULL);
}

x87_float80_t x87_sin(x87_ctx_t ctx, x87_float80_t a)
{
    return x87_sin_f(ctx, a, NULL, NULL);
}

x87_float80_t x87_cos(x87_ctx_t ctx, x87_float80_t a)
{
    return x87_cos_f(ctx, a, NULL, NULL);
}

x87_float80_t x87_tan(x87_ctx_t ctx, x87_float80_t a)
{
    return x87_tan_f(ctx, a, NULL, NULL);
}

x87_float80_t x87_atan2(x87_ctx_t ctx, x87_float80_t y, x87_float80_t x)
{
    return x87_atan2_f(ctx, y, x, NULL);
}

x87_float80_t x87_asin(x87_ctx_t ctx, x87_float80_t a)
{
    x87_state_t st = {ctx, 0u, false, false, false};
    return x87_state_asin(&st, a);
}

x87_float80_t x87_acos(x87_ctx_t ctx, x87_float80_t a)
{
    x87_state_t st = {ctx, 0u, false, false, false};
    return x87_state_acos(&st, a);
}

x87_float80_t x87_f2xm1(x87_ctx_t ctx, x87_float80_t a)
{
    return x87_f2xm1_f(ctx, a, NULL);
}

x87_float80_t x87_fyl2x(x87_ctx_t ctx, x87_float80_t x, x87_float80_t y)
{
    return x87_fyl2x_f(ctx, x, y, NULL);
}

x87_float80_t x87_exp(x87_ctx_t ctx, x87_float80_t a)
{
    x87_state_t st = {ctx, 0u, false, false, false};
    return x87_state_exp(&st, a);
}
