/*==========================================================================
  make_function_name_parser
  -------------------------
  Copyright: Joel Yliluoma
  This program (make_function_name_parser) is distributed under the terms of
  the GNU General Public License (GPL) version 3.
  See gpl.txt for the license text.
============================================================================*/

#define FUNCTIONPARSER_SUPPORT_DEBUGGING

#include <set>
#include <iostream>
#include <iomanip>
#include <sstream>
#include <string.h>

#include "fparser.hh"
#include "fpconfig.hh"
#include "extrasrc/fptypes.hh"

using namespace FUNCTIONPARSERTYPES;

struct FuncDefinition
{
    const char opname[8];
    const char name[8];
    unsigned flags;
    unsigned length;
};
#define len(s) (s[1]?(s[2]?(s[3]?(s[4]?(s[5]?(s[6]?(s[7]?8:7):6):5):4):3):2):1)
static const FuncDefinition Functions[] = // indexed by opcode
{
#define o(code, funcname, nparams, options) \
    { #code, #funcname, options | (nparams << 24), len(#funcname) },
    FUNCTIONPARSER_LIST_FUNCTION_OPCODES(o)
#undef o
};
#undef len
static constexpr unsigned FUNC_AMOUNT = sizeof(Functions) / sizeof(*Functions);

static void Compile(std::ostream& outStream, const std::string& prefix, std::size_t length)
{
    // if the prefix matches, check what we've got
    outStream << "/* prefix " << prefix << " */";

    for(std::size_t a=0; a<FUNC_AMOUNT; ++a)
        if(prefix == Functions[a].name
        && length == Functions[a].length)
        {
            outStream << "return (" << Functions[a].opname << "<<16) | 0x";
            outStream << std::hex << std::uppercase << (Functions[a].flags | length);
            outStream << std::dec << "u;";
            outStream << "\n    ";
            return;
        }

    std::size_t n_possible_children = 0;
    for(std::size_t a=0; a<FUNC_AMOUNT; ++a)
    {
        if(Functions[a].length != length) continue;
        if(Functions[a].length < prefix.size()) continue;
        if(prefix == std::string(Functions[a].name, prefix.size()))
            ++n_possible_children;
    }

    if(n_possible_children == 1)
    {
        for(std::size_t a=0; a<FUNC_AMOUNT; ++a)
        {
            if(Functions[a].length != length) continue;
            if(Functions[a].length < prefix.size()) continue;
            if(prefix == std::string(Functions[a].name, prefix.size()))
            {
                if(prefix != Functions[a].name)
                {
                    std::size_t tmpbytes = length - prefix.size();
                    if(tmpbytes > 2)
                    {
                        outStream << "{";
                        outStream << "static const char tmp[" << tmpbytes << "] = {";
                        for(std::size_t b=prefix.size(); b<length; ++b)
                        {
                            if(b > prefix.size()) outStream << ',';
                            outStream << "'" << Functions[a].name[b] << "'";
                        }
                        outStream << "};\n    ";
                    }

                    if(tmpbytes > 2)
                        outStream << "if(std::memcmp(uptr+" << prefix.size() << ", tmp, " << tmpbytes << ") == 0) ";
                    else
                    {
                        outStream << "if(";
                        for(std::size_t b=prefix.size(); b<length; ++b)
                        {
                            if(b != prefix.size()) outStream << "\n    && ";
                            outStream << "'" << Functions[a].name[b] << "' == uptr[" << b << "]";
                        }
                        outStream << ") ";
                    }

                    outStream << "return (" << Functions[a].opname << "<<16) | 0x";
                    outStream << std::hex << std::uppercase << (Functions[a].flags | length);
                    outStream << std::dec << "u;";
                    outStream << "\n    return " << length << ";";
                    if(tmpbytes > 2) outStream << " }";
                    outStream << "\n    ";
                }
            }
        }
        return;
    }

    std::set<char> possible_children;
    for(std::size_t a=0; a<FUNC_AMOUNT; ++a)
    {
        if(Functions[a].length != length) continue;
        if(Functions[a].length <= prefix.size()) continue;
        if(prefix == std::string(Functions[a].name, prefix.size()))
        {
            char c = Functions[a].name[prefix.size()];
            possible_children.insert(c);
        }
    }

    if(possible_children.empty())
    {
        outStream << "return " << length << ";\n    ";
    }
    else
    {
        if(possible_children.size() == 1)
        {
            for(std::set<char>::const_iterator
                i = possible_children.begin();
                i != possible_children.end();
                ++i)
            {
                outStream << "if('" << *i << "' == uptr[" << prefix.size() << "]) {\n    ";
                std::string tmp(prefix);
                tmp += *i;
                Compile(outStream, tmp, length);
                outStream << "}";
            }
            outStream << "return " << length << ";";
        }
        else
        {
            outStream << "switch(uptr[" << prefix.size() << "]) {\n    ";
            for(std::set<char>::const_iterator
                i = possible_children.begin();
                i != possible_children.end();
                ++i)
            {
                outStream << "case '" << *i << "':\n    ";
                std::string tmp(prefix);
                tmp += *i;
                Compile(outStream, tmp, length);
            }
            outStream << "default: return " << length << "; }\n    ";
        }
    }
}

int main()
{
    std::ostringstream outStream;
/*
    unsigned shift, code1, code2, code3, mask;
    for(unsigned masks = 6; masks <= 6; ++masks)
    {
    fprintf(stderr, "Trying masks %u\n", masks);
    for(shift=0; shift<64; ++shift)
    for(code1 = 1; code1 <= 256; ++code1)
    for(code2 = 1; code2 <= 256; ++code2)
    for(code3 = 1; code3 <= 256; ++code3)
    {
        unsigned s1 = 1 + 16 * ((shift>>0)&3);
        unsigned s2 = 1 + 16 * ((shift>>2)&3);
        unsigned s3 = 1 + 16 * ((shift>>4)&3);

        mask = (1 << masks) - 1;
        static bool used[1<<24];
        memset(used, 0, 1<<masks);
        bool bad = false;
        unsigned min = 1<<masks, max = 0;
        for(std::size_t a=0; a<FUNC_AMOUNT; ++a)
        {
            unsigned length = Functions[a].length;
            unsigned long w2 = 0;
            for(unsigned b=0; b<length; ++b)
            {
                unsigned char c = Functions[a].name[b];
                w2 ^= w2 >> s1;
                w2 *= code1;
                w2 ^= w2 >> s2;
                w2 *= code2;
                w2 ^= w2 >> s3;
                w2 *= code3;
                w2 += c;
            }
            w2 &= masks;
            if(used[w2]) { bad=true; break; }
            used[w2] = true;
            if(w2 < min) min = w2;
            if(w2 > max) max = w2;
        }
        if(!bad)
        {
            fprintf(stderr, "Worked: mask=0x%X shift=%d code1=%u,code2=%u,code3=%u -- min=%d max=%d range=%d/%d\n",
                mask,
                shift,
                code1,code2,code3,
                min,max,max-min+1, FUNC_AMOUNT);
            if(max-min+1 == 59)
                goto chosen;
        }
    }
    }
    fprintf(stderr, "Nothing worked\n");
chosen:
*/

/*
    outStream << R"(
    if(nameLength <= 5 && sizeof(unsigned long) == 8)
    {
        constexpr unsigned char xorm=0x)" << std::hex << std::uppercase << xorm << R"(;
        constexpr unsigned shift=)" << std::dec << shift
            << ", shift2=" << shift2
            << ", shift3=" << shift3
            << ", mask=0x" << std::hex << std::uppercase << mask << R"(;
        unsigned char temp[8] = {xorm,xorm,xorm,xorm,xorm,xorm,xorm,xorm};
        const unsigned n = sizeof(unsigned long)*8-32;
        // ^ avoids compiler warning when not 64-bit
        //   evaluates to 32 when sizeof(long)==8,
        //   evaluates to 0  when sizeof(long)==0.
        memcpy(temp, uptr, nameLength);
        unsigned long w = ((unsigned long)temp[0] << 0) | ((unsigned long)temp[1] << 8)
                        | ((unsigned long)temp[2] << 16) | ((unsigned long)temp[3] << 24)
                        | ((unsigned long)temp[4] << (n+0)) | ((unsigned long)temp[5] << (n+8))
                        | ((unsigned long)temp[6] << (n+16)) | ((unsigned long)temp[7] << (n+24));
        constexpr unsigned long x = (xorm * 0x01010101ul);
        w ^= x | (x << n);
        unsigned w2 = (w ^ ((w>>shift)|(w<<(n+32-shift))));
        w2 = (w2) ^ ((w2*shift3) >> shift2);
        w2 &= mask;
        switch(w2)
        {
)";
    for(std::size_t a=0; a<FUNC_AMOUNT; ++a)
    {
        unsigned char temp[8] = {xorm,xorm,xorm,xorm,xorm,xorm,xorm,xorm};
        const unsigned n = sizeof(unsigned long)*8-32;
        // ^ avoids compiler warning when not 64-bit
        //   evaluates to 32 when sizeof(long)==8,
        //   evaluates to 0  when sizeof(long)==0.
        unsigned length = Functions[a].length;
        memcpy(temp, Functions[a].name, length);
        unsigned long w = ((unsigned long)temp[0] << 0) | ((unsigned long)temp[1] << 8)
                        | ((unsigned long)temp[2] << 16) | ((unsigned long)temp[3] << 24)
                        | ((unsigned long)temp[4] << (n+0)) | ((unsigned long)temp[5] << (n+8))
                        | ((unsigned long)temp[6] << (n+16)) | ((unsigned long)temp[7] << (n+24));
        unsigned long x = (xorm * 0x01010101ul);
        w ^= x | (x << n);
        unsigned w2 = (w ^ ((w>>shift)|(w<<(n+32-shift))));
        w2 = (w2) ^ ((w2*shift3) >> shift2);
        w2 &= mask;
        outStream << "        case 0x" << std::hex << std::uppercase
                  << std::setfill('0') << std::setw(2)
                  << w2
                  << ": if(w == 0x"
                  << std::setfill('0') << std::setw(5*2+1)
                  << w
                  << ") "
                  << "return (" << Functions[a].opname << "<<16) | 0x"
                  << std::hex << std::uppercase << (Functions[a].flags | length)
                  << std::dec << "u; else break;\n";
    }*/
    outStream << R"(
    /*    }
    }
    else*/
    {
        switch(nameLength)
        {
    )";
    std::set<unsigned> lengthSet;
    for(std::size_t a=0; a<FUNC_AMOUNT; ++a)
        lengthSet.insert(Functions[a].length);
    for(std::set<unsigned>::iterator
        i = lengthSet.begin(); i != lengthSet.end(); ++i)
    {
        outStream << "         case " << *i << ":\n    ";
        Compile(outStream, "", *i);
        outStream << "\n    ";
    }
    outStream << R"(
        default: break;
        }
    }
)";
    //CPPcompressor Compressor;
    std::cout << outStream.str();
    //std::cout << Compressor.Compress(outStream.str(), "l");
}
