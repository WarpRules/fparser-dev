/* NOTE:
  Do not include this file in your project. The fparser.cc file #includes
this file internally and thus you don't need to do anything (other than keep
this file in the same directory as fparser.cc).

  Part of this file is generated code (by using the make_function_name_parser
utility, found in the development version of this library). It's not intended
to be modified by hand.
*/

    unsigned nameLength = 0;
    const unsigned maximumNameLength = 0x80000000U-8;
    /*
    Due to the manner the identifier lengths are returned from
    the readOpcode() function, the maximum supported length for
    identifiers is 0x7FFFFFFF bytes. We minus 8 here to add some
    buffer, because of the multibyteness of UTF-8.
    Function names are limited to 0x00FF bytes instead.
    The maximum known function name is actually only 5 bytes long.
    */
    const unsigned char* const uptr = (const unsigned char*) input;
    /*
    The identifier parser forms a state machine.
    We accept the following:
        "A-Za-z_"
        "0-9"     (NOT in first position)
        any valid utf8 sequence, EXCEPT
            surrogate (U+D800 - U+DFFF)
            any space character listed in SkipSpace() in fparser.cc
    In other words:
        [30-39] (NOT in first position)       U+0030 - U+0039 "0-9"
        [40-5A]                               U+0040 - U+005A "A-Z"
        [5F-7A]                               U+005F - U+007A "a-z" and "_"
        [C0-DF] [80-BF]                       U+00A0 - U+07FF
            but not [C0-C1] [*]               (invalid utf8 encoding)
            but not [C2]    [A0]              U+00A0 (nbsp)
        [E0-EF] [80-BF] [80-BF]               U+0800 - U+FFFF
            but not [E0]    [80-9F] [*]       (invalid utf8 encoding)
            but not [E2]    [80]    [80-8B]   U+2000 - U+200B
            but not [E2]    [80]    [AF]      U+202F (narrow no-break space)
            but not [E2]    [81]    [9F]      U+205F (medium mathematical space)
            but not [E3]    [80]    [80]      U+3000 (ideographic space)
            but not [ED]    [A0-BF] [80-BF]   U+D800 - U+DFFF (surrogate)
        [F0-F7] [80-BF] [80-BF] [80-BF]       U+10000 - U+1FFFFF
            but not [F0]    [80-8F] [*] [*]   (invalid utf8 encoding)
            but not [F4]    [90-BF] [*] [*]   U+110000 - U+13FFFF
            but not [F5-F7] [*]     [*] [*]   U+140000 - U+1FFFFF
    */
#if defined(__GNUC__)
    #define bsr(x)   (__builtin_clz(x) ^ (sizeof(int) * CHAR_BIT - 1))
    auto tp_msb  = [&](unsigned x) { return bsr(255&~x); };
    auto tp_len  = [&](unsigned x) { return 7-tp_msb(x); };
#else
    auto bsr = [](unsigned x) -> unsigned
    {
        unsigned r = 0;
        if(x & 0xF0) { x >>= 4; r |= 4; }
        if(x & 0x0C) { x >>= 2; r |= 2; }
        if(x & 0x02) { x >>= 1; r |= 1; }
        return r;
    };
    auto tp_msb  = [&](unsigned x) { return bsr(~x); };
    auto tp_len  = [&](unsigned x) { return 7-tp_msb(x); };
#endif
    bool first = true;
    for(; nameLength < maximumNameLength; first=false) [[likely]]
    {
        unsigned byte = uptr[nameLength];
        unsigned len = tp_len(byte);
        if(byte == 0xFF) [[unlikely]] { break; }
        if(!(byte & 0x80))
        {
            if(byte & 0x40) // 40-7F
            {
                // Valid characters in 40..7F: A-Za-z_
                // Valid bitmask for 40..5F: 01111111111111111111111111100001
                // Valid bitmask for 60..7F: 01111111111111111111111111100000
                if(sizeof(unsigned long) == 8)
                {
                    const unsigned n = sizeof(unsigned long)*8-32;
                    // ^ avoids compiler warning when not 64-bit
                    unsigned long masklow6bits = 1UL << (byte & 0x3F);
                    if(masklow6bits & ~((1UL << 0) | (0x0FUL << (0x1B  ))
                                      | (1UL << n) | (0x1FUL << (0x1B+n))))
                        { ++nameLength; continue; }
                }
                else
                {
                    unsigned masklow5bits = 1 << (byte & 0x1F);
                    if((masklow5bits & ~(1 | (0x1F << 0x1B))) || byte == '_')
                        { ++nameLength; continue; }
                }
            }
            else [[likely]] // 00-3F
            {
                if(first) [[unlikely]] break;
                if(sizeof(unsigned long) == 8)
                {
                    // Valid bitmask for 00..1F: 00000000000000000000000000000000
                    // Valid bitmask for 20..3F: 00000000000000001111111111000000
                    const unsigned n = sizeof(unsigned long)*8-32;
                    // ^ avoids compiler warning when not 64-bit
                    unsigned long masklow6bits = 1UL << byte;
                    if(masklow6bits & (((1UL << 10)-1UL) << (16+n)))
                        { ++nameLength; continue; }
                }
                else
                {
                    if(byte >= '0' && byte <= '9')
                        { ++nameLength; continue; }
                }
            }
            break;
        }
        else [[unlikely]] // 80-FF
        {
            // tp_len gives:
            //    0  for 00-7F
            //    1  for 80-BF
            //    2  for C0-DF
            //    3  for E0-EF
            //    4  for F0-F7
            //    5  for F8-FB
            //    6  for FC-FD
            //    7  for FE
            //    undefined for FF
            // Create a big-endian word representation of the first 4 bytes:
            if(len < 2 || len > 4) [[unlikely]] break;
            unsigned char c = uptr[nameLength+2];
            unsigned char temp[4] = {
                uptr[nameLength+0],
                uptr[nameLength+1],
                len >= 3 ? c                  : (unsigned char)0x80,
                len >= 4 ? uptr[nameLength+3] : (unsigned char)0x80 };
            const unsigned be = (temp[0] << 24) | (temp[1] << 16)
                              | (temp[2] << 8) | (temp[3] << 0);
            //   x ^ 0x80 converts:
            //         00-7F to 80-FF
            //         80-BF to 00-3F
            //         C0-FF to 40-7F
            // Thus we can check whether byte is in 80-BF range
            // by checking whether the xorred byte is < 0x40
            // which can be done with verifying that & 0xC0 is unset.
            static const constexpr unsigned invalid_ranges[][2] =
            {
                { 0x00000000, 0xC27FFFFF },
                { 0xC2A08080, 0xC2A08080 }, // 00A0
                { 0xE0000000, 0xE09FFFFF },
                { 0xE2808000, 0xE2808BFF }, // 2000-200B
                { 0xE280AF80, 0xE280AF80 }, // 202F
                { 0xE2819F80, 0xE2819F80 }, // 205F
                { 0xE3808080, 0xE3808080 }, // 3000
                { 0xEDA00000, 0xEDFFFFFF }, // D800-DFFF
                { 0xF0000000, 0xF08FFFFF },
                { 0xF4900000, 0xFFFFFFFF }, // 110000+
            };
            unsigned n = sizeof(invalid_ranges) / sizeof(invalid_ranges[0]);
            unsigned l=0, r=n, m=2;
            for(;;)
            {
                if (invalid_ranges[m][1] < be)
                    l = m + 1;
                else
                    r = m;
                if(l >= r) break;
                m = (l+r) >> 1;
            }
            if((be >= invalid_ranges[l][0] && be <= invalid_ranges[l][1])
            || ((be ^ 0x00808080) & 0x00C0C0C0)) [[unlikely]]
                break;
            nameLength += len;
        }
    }
#undef bsr
#ifndef FP_NO_TEST_FOR_FUNCTIONS
    /* This function generated with make_function_name_parser.cc */
    {
        switch(nameLength)
        {
             case 2:
    /* prefix  */if('i' == uptr[0]
    && 'f' == uptr[1]) return (cIf<<16) | 0x90000002u;
    return 2;

             case 3:
    /* prefix  */switch(uptr[0]) {
    case 'a':
    /* prefix a */switch(uptr[1]) {
    case 'b':
    /* prefix ab */if('s' == uptr[2]) return (cAbs<<16) | 0x91000003u;
    return 3;
    case 'r':
    /* prefix ar */if('g' == uptr[2]) return (cArg<<16) | 0xA9000003u;
    return 3;
    default: return 3; }
    case 'c':
    /* prefix c */switch(uptr[1]) {
    case 'o':
    /* prefix co */switch(uptr[2]) {
    case 's':
    /* prefix cos */return (cCos<<16) | 0xC1000003u;
    case 't':
    /* prefix cot */return (cCot<<16) | 0xC1000003u;
    default: return 3; }
    case 's':
    /* prefix cs */if('c' == uptr[2]) return (cCsc<<16) | 0xC1000003u;
    return 3;
    default: return 3; }
    case 'e':
    /* prefix e */if('x' == uptr[1]
    && 'p' == uptr[2]) return (cExp<<16) | 0x81000003u;
    return 3;
    case 'i':
    /* prefix i */if('n' == uptr[1]
    && 't' == uptr[2]) return (cInt<<16) | 0x81000003u;
    return 3;
    case 'l':
    /* prefix l */if('o' == uptr[1]
    && 'g' == uptr[2]) return (cLog<<16) | 0x81000003u;
    return 3;
    case 'm':
    /* prefix m */switch(uptr[1]) {
    case 'a':
    /* prefix ma */if('x' == uptr[2]) return (cMax<<16) | 0x92000003u;
    return 3;
    case 'i':
    /* prefix mi */if('n' == uptr[2]) return (cMin<<16) | 0x92000003u;
    return 3;
    default: return 3; }
    case 'p':
    /* prefix p */if('o' == uptr[1]
    && 'w' == uptr[2]) return (cPow<<16) | 0x82000003u;
    return 3;
    case 's':
    /* prefix s */switch(uptr[1]) {
    case 'e':
    /* prefix se */if('c' == uptr[2]) return (cSec<<16) | 0xC1000003u;
    return 3;
    case 'i':
    /* prefix si */if('n' == uptr[2]) return (cSin<<16) | 0xC1000003u;
    return 3;
    default: return 3; }
    case 't':
    /* prefix t */if('a' == uptr[1]
    && 'n' == uptr[2]) return (cTan<<16) | 0xC1000003u;
    return 3;
    default: return 3; }

             case 4:
    /* prefix  */switch(uptr[0]) {
    case 'a':
    /* prefix a */switch(uptr[1]) {
    case 'c':
    /* prefix ac */if('o' == uptr[2]
    && 's' == uptr[3]) return (cAcos<<16) | 0xA1000004u;
    return 4;
    case 's':
    /* prefix as */if('i' == uptr[2]
    && 'n' == uptr[3]) return (cAsin<<16) | 0xA1000004u;
    return 4;
    case 't':
    /* prefix at */if('a' == uptr[2]
    && 'n' == uptr[3]) return (cAtan<<16) | 0xA1000004u;
    return 4;
    default: return 4; }
    case 'c':
    /* prefix c */switch(uptr[1]) {
    case 'b':
    /* prefix cb */if('r' == uptr[2]
    && 't' == uptr[3]) return (cCbrt<<16) | 0x81000004u;
    return 4;
    case 'e':
    /* prefix ce */if('i' == uptr[2]
    && 'l' == uptr[3]) return (cCeil<<16) | 0x81000004u;
    return 4;
    case 'o':
    /* prefix co */switch(uptr[2]) {
    case 'n':
    /* prefix con */if('j' == uptr[3]) return (cConj<<16) | 0x89000004u;
    return 4;
    case 's':
    /* prefix cos */if('h' == uptr[3]) return (cCosh<<16) | 0xC1000004u;
    return 4;
    default: return 4; }
    default: return 4; }
    case 'e':
    /* prefix e */{static const char tmp[3] = {'x','p','2'};
    if(std::memcmp(uptr+1, tmp, 3) == 0) return (cExp2<<16) | 0x81000004u;
    return 4; }
    case 'i':
    /* prefix i */{static const char tmp[3] = {'m','a','g'};
    if(std::memcmp(uptr+1, tmp, 3) == 0) return (cImag<<16) | 0x89000004u;
    return 4; }
    case 'l':
    /* prefix l */{static const char tmp[3] = {'o','g','2'};
    if(std::memcmp(uptr+1, tmp, 3) == 0) return (cLog2<<16) | 0x81000004u;
    return 4; }
    case 'r':
    /* prefix r */{static const char tmp[3] = {'e','a','l'};
    if(std::memcmp(uptr+1, tmp, 3) == 0) return (cReal<<16) | 0x89000004u;
    return 4; }
    case 's':
    /* prefix s */switch(uptr[1]) {
    case 'i':
    /* prefix si */if('n' == uptr[2]
    && 'h' == uptr[3]) return (cSinh<<16) | 0xC1000004u;
    return 4;
    case 'q':
    /* prefix sq */if('r' == uptr[2]
    && 't' == uptr[3]) return (cSqrt<<16) | 0x81000004u;
    return 4;
    default: return 4; }
    case 't':
    /* prefix t */{static const char tmp[3] = {'a','n','h'};
    if(std::memcmp(uptr+1, tmp, 3) == 0) return (cTanh<<16) | 0xC1000004u;
    return 4; }
    default: return 4; }

             case 5:
    /* prefix  */switch(uptr[0]) {
    case 'a':
    /* prefix a */switch(uptr[1]) {
    case 'c':
    /* prefix ac */{static const char tmp[3] = {'o','s','h'};
    if(std::memcmp(uptr+2, tmp, 3) == 0) return (cAcosh<<16) | 0xA1000005u;
    return 5; }
    case 's':
    /* prefix as */{static const char tmp[3] = {'i','n','h'};
    if(std::memcmp(uptr+2, tmp, 3) == 0) return (cAsinh<<16) | 0xA1000005u;
    return 5; }
    case 't':
    /* prefix at */if('a' == uptr[2]) {
    /* prefix ata */if('n' == uptr[3]) {
    /* prefix atan */switch(uptr[4]) {
    case '2':
    /* prefix atan2 */return (cAtan2<<16) | 0xA2000005u;
    case 'h':
    /* prefix atanh */return (cAtanh<<16) | 0x81000005u;
    default: return 5; }
    }return 5;}return 5;default: return 5; }
    case 'f':
    /* prefix f */{static const char tmp[4] = {'l','o','o','r'};
    if(std::memcmp(uptr+1, tmp, 4) == 0) return (cFloor<<16) | 0x81000005u;
    return 5; }
    case 'h':
    /* prefix h */{static const char tmp[4] = {'y','p','o','t'};
    if(std::memcmp(uptr+1, tmp, 4) == 0) return (cHypot<<16) | 0x82000005u;
    return 5; }
    case 'l':
    /* prefix l */{static const char tmp[4] = {'o','g','1','0'};
    if(std::memcmp(uptr+1, tmp, 4) == 0) return (cLog10<<16) | 0x81000005u;
    return 5; }
    case 'p':
    /* prefix p */{static const char tmp[4] = {'o','l','a','r'};
    if(std::memcmp(uptr+1, tmp, 4) == 0) return (cPolar<<16) | 0xCA000005u;
    return 5; }
    case 't':
    /* prefix t */{static const char tmp[4] = {'r','u','n','c'};
    if(std::memcmp(uptr+1, tmp, 4) == 0) return (cTrunc<<16) | 0x81000005u;
    return 5; }
    default: return 5; }


        default: break;
        }
    }
#endif
    return nameLength;
