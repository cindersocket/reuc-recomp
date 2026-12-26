"""Read the common operators, commands, numbers and quoted literals of the actors' scripts directly (game_009, for the Vita). UC_VITA_TOKEN=0 off, 1 (default), 2 checks
every word against the translated code; UC_VITA_INTEGER=0 and UC_VITA_LITERALS=0 leave these two out. Includes vita_script_scan.py and vita_script_character.py."""
import argparse
from pathlib import Path
import vita_script_character


PLAN = r"""
namespace actor_token {
struct Op {
    unsigned char bytes[12];
    unsigned short value;
    unsigned char kind;
    unsigned char width; // high nibble counts spaces
};
static_assert(sizeof(Op)==16);
struct Plan {
    Op ops[65];
};
static Plan* plan(unsigned src) {
    static const bool enabled=[] {
        const auto* s=std::getenv("UC_VITA_PREDECODE");
        return s && *s=='1' && !s[1];
    }();
    if(!enabled)return nullptr;
    static thread_local Plan plans[16]{};
    return &plans[(src*2654435761u)>>28];
}
static void next(ppc::Ctx&,Op*);
}
"""

HEADER = r"""
#include <bit>
namespace actor_token {
using ppc::Ctx;
static void translated(Ctx& c);
static int mode() {
    static const int choice=[] {
        auto s=std::getenv("UC_VITA_TOKEN");
        if(std::getenv("UC_LEAF_OFF") || std::getenv("UC_LEAF_VERIFY"))return 0;
        return s ? ((*s=='1'||*s=='2') && !s[1] ? *s-'0' : 0) : 1;
    }();
    return choice;
}
static bool ram(unsigned a,unsigned size) {
    return a-0x80000000u<=0x01800000u-size || a-0x90000000u<=0x04000000u-size;
}
static bool overlap(unsigned a,unsigned n,unsigned b,unsigned m) {
    return a<b+m && b<a+n;
}
struct Token {
    unsigned kind,len,spaces,slot,dest,value;
    static bool integers() {
        static const bool on=[] {
            const auto* s=std::getenv("UC_VITA_INTEGER");
            return !s || (*s=='1' && !s[1]);
        }();
        return on;
    }
    bool number(const unsigned char* p) {
        if(!integers() || unsigned(p[0]-'0')>9)return false;
        // The fourth byte is available even after eight leading spaces.
        value=0;
        for(len=0;len<3 && unsigned(p[len]-'0')<10;++len)
            value=value*10+p[len]-'0';
        if(p[len]=='.' || unsigned(p[len]-'0')<10)return false;
        kind=1;
        return true;
    }
    static bool constants(Ctx& c) {
        const unsigned k=c.r[2]-30352;
        if((k&3) || !ram(k,40) || overlap(k,40,c.r[1]-2112,2120) ||
           overlap(k,40,c.r[3],3976) ||
           ppc::rd32_ram(c,k)!=0 || ppc::rd32_ram(c,k+8)!=0x3f800000 ||
           ppc::rd32_ram(c,k+20)!=0x41200000 || ppc::rd32_ram(c,k+32)!=0x43300000 ||
           ppc::rd32_ram(c,k+36)!=0x80000000)return false;
        return true;
    }
    bool parse(const unsigned char* p) {
        for(spaces=0;spaces<8 && p[spaces]==' ';++spaces) {}
        p+=spaces;
        len=2;
        switch(p[0]) {
        case '&': if(p[1]!='&')return false; kind=4;break;
        case '|': if(p[1]!='|')return false; kind=5;break;
        case '>': if(p[1]=='=') kind=8;else {kind=6;len=1;}break;
        case '<': if(p[1]=='=') kind=9;else {kind=7;len=1;}break;
        case '=': if(p[1]!='=')return false; kind=10;break;
        case '!': if(p[1]!='=')return false; kind=11;break;
        case 'i':
            if(p[1]=='f')return false;
            [[fallthrough]];
        case 'g':
            if((p[1]|p[2]|p[3])&128)return false;
            kind=12;len=4;break;
        default:if(!number(p))return false;
        }
        return true;
    }
    bool decode(Ctx& c, Op* op=nullptr) {
        unsigned sp=c.r[1],vm=c.r[3],src=c.r[4];
        constexpr unsigned alphabet=script_character::address;
        if (c.lr!=0x80077E60u || uc::rollback_memory_base || ((vm|sp)&3) ||
            !ram(sp-2112,2120) || !ram(vm,3976) || !ram(src,12) ||
            overlap(sp-2112,2120,src,12) || overlap(sp-2112,2120,vm,3976) ||
            overlap(sp-2112,2120,alphabet,12) || overlap(vm,3976,alphabet,12) ||
            overlap(vm,3976,src,12)) return false;
        const auto* p=ppc::hp(c,src);
        // A nested call can replace any plan. Compare every byte the parser
        // can read here and recheck dynamic state even on a hit.
        if(op && op->kind && !std::memcmp(p,op->bytes,12)) {
            kind=op->kind;
            spaces=op->width>>4;
            len=op->width&15;
            value=op->value;
            if(mode()==2) {
                static thread_local unsigned hits;
                if(++hits==1 || !(hits%100000))std::fprintf(stderr,"[plan] hits=%u\n",hits);
            }
        }else {
            if(!parse(p))return false;
            if(op) {
                std::memcpy(op->bytes,p,12);
                op->kind=kind;
                op->width=(spaces<<4)|len;
                op->value=kind==1 ? value : 0;
            }
        }
        if(kind==1 && !constants(c))return false;
        // Spaces match entry zero. Each operator and command initial misses
        // both groups, so its final leaf contributes one additional poll.
        static constexpr unsigned char expected[12]={' ','{','}',',','\'','"',9,13,10,'$',0,0};
        if ((c.poll_count&2047)+spaces+1+(kind==1 ? len : 0)>=2048 ||
            std::memcmp(ppc::hp(c,alphabet),expected,12)) return false;
        slot=ppc::rd32_ram(c,vm+132);
        if(slot>=63 || ppc::rd32_ram(c,vm)>=16)return false;
        dest=vm+136+slot*60;
        return true;
    }
    void apply(Ctx& c) const {
        unsigned sp=c.r[1],vm=c.r[3],src=c.r[4]+spaces;
        auto* alphabet=ppc::hp(c,script_character::address);
        ppc::wr32_stack(c,sp-2064,sp);
        ppc::wr32_stack(c,sp+4,c.lr);
        ppc::wr32_stack(c,sp-2112,sp-2064);
        std::memcpy(ppc::hp(c,sp-2104),alphabet,12);
        for(unsigned i=26;i<=31;++i)ppc::wr32_stack(c,sp-2088+4*(i-26),c.r[i]);
        for(unsigned r=5;r<=12;++r)c.r[r]=alphabet[15-r];
        c.r[0]=0;
        c.r[3]=ppc::rd8_ram(c,src);
        ppc::op_cmp(c,0,3,0);
        c.ctr=0;
        c.poll_count+=spaces+1;
        ppc::wr32_ram(c,dest,kind);
        if(kind==1) {
            // The integer conversion leaves its last digit in f1 and in
            // the two stack words used to synthesize a biased double.
            unsigned digit=value%10;
            ppc::wr32_stack(c,sp-2080,sp-2064);
            ppc::wr32_stack(c,sp-2072,0x43300000);
            ppc::wr32_stack(c,sp-2068,0x80000000u|digit);
            c.f[1]=double(digit);
            c.poll_count+=len;
            ppc::wr32_ram(c,dest+4,std::bit_cast<unsigned>(float(value)));
        }
        if(kind==12) {
            std::memcpy(ppc::hp(c,dest+4),ppc::hp(c,src),4);
            gx::note_write_range(dest+4,4);
            ppc::wr8_ram(c,dest+8,0);
        }
        ppc::wr32_ram(c,vm+132,slot+1);
        c.r[3]=src+len;
        c.r[4]=kind==1 ? slot : kind==12 ? 0 : kind;
    }
};
// Only reached on a miss in the short operator/command parser.
struct Literal {
    unsigned kind, spaces, len, slot, dest;
    static bool enabled() {
        static const bool on=[] {
            const auto* text=std::getenv("UC_VITA_LITERALS");
            return !text || (text[0]=='1' && !text[1]);
        }();
        return on;
    }
    bool decode(Ctx& c) {
        unsigned sp=c.r[1],vm=c.r[3],src=c.r[4];
        constexpr unsigned alphabet=script_character::address;
        static constexpr unsigned char expected[12]={' ','{','}',',','\'','"',9,13,10,'$',0,0};
        if (c.lr!=0x80077E60u || uc::rollback_memory_base || ((vm|sp)&3) ||
            !ram(sp-2112,2120) || !ram(vm,3976) || !ram(src,32) ||
            overlap(sp-2112,2120,src,32) || overlap(sp-2112,2120,vm,3976) ||
            overlap(sp-2112,2120,alphabet,12) || overlap(vm,3976,alphabet,12) ||
            overlap(vm,3976,src,32) || std::memcmp(ppc::hp(c,alphabet),expected,12)) return false;
        const auto* p=ppc::hp(c,src);
        for(spaces=0;spaces<8 && p[spaces]==' ';++spaces) {}
        p+=spaces;
        slot=ppc::rd32_ram(c,vm+132);
        if(slot>=63 || ppc::rd32_ram(c,vm)>=16)return false;
        dest=vm+136+slot*60;
        unsigned polls=spaces;
        if(!*p) {
            kind=0;
            len=0;
            polls+=2;
        } else if(*p=='\'' || *p=='"') {
            kind=2;
            for(len=1;len<24 && p[len] && p[len]!='\'' && p[len]!='"';++len) {}
            if(len==24 || !p[len])return false;
            polls+=len;
            ++len;
        } else if((*p=='f'||*p=='t') && p[1]==' ') {
            if(!Token::constants(c))return false;
            kind=3;
            len=1;
            ++polls;
        } else if(unsigned(*p-'0')<=9 && p[1]=='.' && unsigned(p[2]-'0')<=9) {
            if(!Token::constants(c) || ppc::rd32_ram(c,c.r[2]-30328)!=0x3dcccccdu)return false;
            kind=1;
            for(len=3;len<24 && unsigned(p[len]-'0')<=9;++len) {}
            if(len==24)return false;
            polls+=len;
        } else return false;
        return (c.poll_count&2047)+polls<2048;
    }
    void apply(Ctx& c) const {
        unsigned sp=c.r[1],vm=c.r[3],src=c.r[4]+spaces;
        auto p=ppc::hp(c,src);
        if(kind==1) {
            float value=float(p[0]-'0'), scale=0.1f;
            ppcv::L<0x30u,false> l(c);
            for(unsigned i=2;i<len;++i) {
                value=ppcv::pmadd(l,float(p[i]-'0'),scale,value);
                scale*=0.1f;
            }
            Token{1,len-1,spaces,slot,dest,unsigned(p[len-1]-'0')}.apply(c);
            ppc::wr32_ram(c,dest+4,ppcv::bits(value));
            c.r[3]=src+len;
            c.f[1]=value;
            return;
        }
        // The last alphabet lookup defines the surviving volatile registers.
        ppc::wr32_stack(c,sp-2064,sp);
        ppc::wr32_stack(c,sp+4,c.lr);
        c.r[1]=sp-2064;
        c.r[4]=kind==3 ? ' ' : *p;
        if(!script_character::run(c))std::abort();
        c.r[1]=sp;
        c.poll_count+=spaces+1;
        if(!kind) {
            c.r[3]=0;
            return;
        }
        if(kind==2) {
            ppc::wr32_ram(c,dest,2);
            if(len>2) {
                std::memcpy(ppc::hp(c,dest+4),p+1,len-2);
                gx::note_write_range(dest+4,len-2);
            }
            ppc::wr8_ram(c,dest+len+2,0);
            c.r[4]=0;
            c.poll_count+=len-2;
        } else {
            ppc::wr32_ram(c,dest,1);
            ppc::wr32_ram(c,dest+4,*p=='t' ? 0x3f800000 : 0);
            c.r[4]=1;
        }
        ppc::wr32_ram(c,vm+132,slot+1);
        c.r[3]=src+len;
    }
};
struct State {
    Ctx cpu;
    unsigned char stack[2120],vm[3976];
    void transfer(Ctx& c,unsigned sp,unsigned object,bool save) {
        auto copy=[&](void* a,void* b,size_t n) {
            if(save)std::memcpy(a,b,n);else std::memcpy(b,a,n);
        };
        copy(&cpu,&c,sizeof c);
        copy(stack,ppc::hp(c,sp-2112),sizeof stack);
        copy(vm,ppc::hp(c,object),sizeof vm);
    }
};
template<class T> __attribute__((noinline)) static void check(Ctx& c,const T& t) {
    unsigned sp=c.r[1],obj=c.r[3];
    static thread_local State before,after;
    before.transfer(c,sp,obj,true);
    t.apply(c);
    after.transfer(c,sp,obj,true);
    before.transfer(c,sp,obj,false);
    translated(c);
    unsigned i=0;
    while(i<sizeof c && ((unsigned char*)&c)[i]==((unsigned char*)&after.cpu)[i])++i;
    int frame=std::memcmp(after.stack,ppc::hp(c,sp-2112),sizeof after.stack);
    int vm=std::memcmp(after.vm,ppc::hp(c,obj),sizeof after.vm);
    if(i<sizeof c || frame || vm) {
        std::fprintf(stderr,"[token] mismatch offset=%u kind=%u frame=%d vm=%d r4=%x/%x polls=%u/%u\n",
                     i,t.kind,frame,vm,c.r[4],after.cpu.r[4],c.poll_count,after.cpu.poll_count);
        std::fflush(stderr);
        std::abort();
    }
    static thread_local unsigned total;
    if constexpr (std::is_same_v<T,Literal>) {
        if(++total==1 || !(total%10000))std::fprintf(stderr,"[literal] verified=%u\n",total);
        return;
    }
    if(++total==1 || !(total%100000))std::fprintf(stderr,"[token] verified=%u\n",total);
    static thread_local unsigned numbers;
    if(t.kind==1 && (++numbers==1 || !(numbers%10000)))
        std::fprintf(stderr,"[token] integers=%u\n",numbers);
}
}
void actor_token::next(ppc::Ctx& c,Op* op) {
    actor_token::Token t;
    if(actor_token::mode() && t.decode(c,op)) {
        if(actor_token::mode()==2)return actor_token::check(c,t);
        return t.apply(c);
    }
    actor_token::Literal literal;
    if(actor_token::mode() && actor_token::Literal::enabled() && literal.decode(c)) {
        if(actor_token::mode()==2)return actor_token::check(c,literal);
        return literal.apply(c);
    }
    actor_token::translated(c);
}
void fn_80077F98(ppc::Ctx& c) {
    actor_token::next(c,nullptr);
}
"""


def generate(path):
    source = vita_script_character.generate(path)
    evaluator = 'void fn_80077408(ppc::Ctx& c) {'
    site = 'c.lr = 0x80077E60u; fn_80077F98(c);'
    if source.count(evaluator) != 1 or source.count(site) != 1:
        raise ValueError('review evaluator dispatch')
    source = source.replace(evaluator, PLAN + evaluator + """
    auto* expression=actor_token::plan(c.r[5]);
    unsigned position=0;""").replace(site, """c.lr = 0x80077E60u;
    actor_token::next(c,expression && position<65 ? &expression->ops[position++] : nullptr);""")
    entry = 'void fn_80077F98(ppc::Ctx& c) {'
    if source.count(entry) != 1:
        raise ValueError('review parser entry')
    return source.replace(entry, HEADER + 'void actor_token::translated(ppc::Ctx& c) {')


def instrument(s):
    """Count parser coverage on the Mac with the matrix probe capture driver."""
    # Count the original leaf separately. Verification also invokes it as an oracle.
    start = 'namespace script_character {'
    lookup = 'static void lookup(ppc::Ctx& c) {'
    if s.count(start) != 1 or s.count(lookup) != 1 or s.count('hle_Leaf_80078A00(c);') != 4:
        raise ValueError("review changed script character calls")
    s = s.replace('hle_Leaf_80078A00(c);', 'original(c);').replace(start, r"""#include <atomic>
extern std::atomic<unsigned> capture;
namespace script_character {
struct Totals {
    unsigned calls=0,old=0;
    ~Totals(){std::fprintf(stderr,"CHARACTER_TOTAL %u %u\n",calls,old);}
};
static thread_local Totals totals;
static bool late() { unsigned t=capture.load();return t>=3720 && t<4080; }
static void original(ppc::Ctx& c) {
    if(late())++totals.old;
    hle_Leaf_80078A00(c);
}
""").replace(lookup, lookup + " if(late())++totals.calls;")
    return s.replace('namespace actor_token {',r"""#include <atomic>
extern std::atomic<unsigned> capture;
namespace actor_token {
struct Totals {
    unsigned queries=0, commands=0, operators=0,bytes=0,integers=0,reused=0;
    unsigned lit[4]{};
    ~Totals(){
        std::fprintf(stderr,"LITERAL_HITS %u %u %u %u\n",lit[0],lit[1],lit[2],lit[3]);
        std::fprintf(stderr,"TOKEN_HITS %u %u %u %u %u %u\n",queries,commands,operators,bytes,integers,reused);
    }
};
static thread_local Totals counts;""",1).replace("    actor_token::Token t;", """    actor_token::Token t;
    bool late=capture.load()>=3720 && capture.load()<4080;
    if(late)++actor_token::counts.queries;
    bool reused=late && op && op->kind && ram(c.r[4],12) &&
                !std::memcmp(op->bytes,ppc::hp(c,c.r[4]),12);""").replace("        if(actor_token::mode()==2)", """        if(late){
            auto& q=actor_token::counts;
            q.reused+=reused;
            if(t.kind==12) ++q.commands; else if(t.kind==1) ++q.integers; else ++q.operators;
            q.bytes+=t.len+t.spaces;
        }
        if(actor_token::mode()==2)""",1).replace(
            "        if(actor_token::mode()==2)return actor_token::check(c,literal);",
            """        if(late)++actor_token::counts.lit[literal.kind];
        if(actor_token::mode()==2)return actor_token::check(c,literal);""")

SELF_TEST = r"""
#include "guest_mem.h"
#include <random>
int main() {
    uc::guest_mem_init();
    ppc::Ctx c{};
    c.mem=uc::guest_mem_base();
    unsigned sp=c.r[1]=0x80009008, obj=0x8000ff40, src=0x8001fffa;
    auto* alphabet=ppc::hp(c,script_character::address);
    std::memcpy(alphabet," {},'\"\t\r\n$\0",12);
    std::mt19937 rng(173);
    const unsigned k=0x80030000;
    ppc::wr32_ram(c,k,0);
    ppc::wr32_ram(c,k+8,0x3f800000);
    ppc::wr32_ram(c,k+20,0x41200000);
    ppc::wr32_ram(c,k+32,0x43300000);
    ppc::wr32_ram(c,k+36,0x80000000);
    unsigned tested=0;
    actor_token::Op cached{};
    for(unsigned spaces=0;spaces<=8;++spaces) {
        for(unsigned op=0;op<(actor_token::Token::integers()?20:12);++op) {
            const char* ops[]={"&&","||","> ","< ",">=","<=","==","!=","gcpi","incm","gABC","ijkl",
                               "0","7","01","10","99","001","100","999"};
            for(unsigned slot=0;slot<63;++slot) {
                for(auto& r:c.r)r=rng();
                c.r[1]=sp;
                c.r[2]=k+30352;
                c.r[3]=obj;
                c.r[4]=src;
                c.lr=0x80077E60u;
                for(auto& field:c.cr)field=rng()&15;
                c.ctr=rng();
                auto* p=ppc::hp(c,src);
                std::memset(p,' ',16);
                std::memcpy(p+spaces,ops[op],std::strlen(ops[op]));
                ppc::wr32_ram(c,obj,rng()%16);
                ppc::wr32_ram(c,obj+132,slot);
                ppc::wr32_ram(c,obj+144+slot*60,rng());
                actor_token::Token token;
                const unsigned extra=op<12?0:std::strlen(ops[op]);
                c.poll_count=2047-spaces-extra;
                if(token.decode(c,&cached))std::abort();
                c.poll_count=2046-spaces-extra;
                if(!token.decode(c,&cached))std::abort();
                actor_token::check(c,token);
                ++tested;
            }
        }
    }
    c.r[4]=src;
    c.r[3]=obj;
    c.poll_count=0;
    actor_token::Token token;
    if(token.decode(c,&cached))std::abort(); // slot 63 is the diagnostic path
    ppc::wr32_ram(c,obj+132,0);
    if(!token.decode(c,&cached))std::abort();
    alphabet[0]=7;
    if(token.decode(c,&cached))std::abort();
    alphabet[0]=' ';
    for(auto word:{"if  ","ifxx","'hi'"," +1 ","#abc","1234","1.5 ","999.","    ","!   ","g\xff  "}) {
        std::memset(ppc::hp(c,src),0,12);
        std::memcpy(ppc::hp(c,src),word,4);
        if(token.decode(c,&cached))std::abort();
    }
    std::memcpy(ppc::hp(c,src),"123 ",4);
    if(actor_token::Token::integers() && !token.decode(c,&cached))std::abort();
    ppc::wr32_ram(c,k+20,0);
    if(token.decode(c,&cached))std::abort();
    c.r[4]=sp-24;
    if(token.decode(c))std::abort();
    ppc::wr32_ram(c,k+20,0x41200000);
    ppc::wr32_ram(c,k+24,0x3dcccccdu);
    actor_token::Literal lit;
    unsigned literal_tests=0;
    for (unsigned spaces=0;spaces<=8;++spaces) {
        for (auto text:{"", "'abc'", "\"A\"", "''", "'abc\"", "f ", "t ", "0.0 ", "1.0 ",
                        "0.9848077530123456 ", "9.123456789012345678901 "}) {
            for(unsigned slot=0;slot<63;++slot) {
                for(auto& r:c.r)r=rng();
                c.r[1]=sp;
                c.r[2]=k+30352;
                c.r[3]=obj;
                c.r[4]=src;
                c.lr=0x80077E60u;
                auto p=ppc::hp(c,src);
                std::memset(p,0,32);
                std::memset(p,' ',spaces);
                std::memcpy(p+spaces,text,std::strlen(text));
                ppc::wr32_ram(c,obj,rng()%16);
                ppc::wr32_ram(c,obj+132,slot);
                unsigned cost=spaces+(*text==0 ? 2 : (*text=='t'||*text=='f') ? 1 : std::strlen(text)-1);
                c.poll_count=2048-cost;
                if(lit.decode(c))std::abort();
                c.poll_count=2047-cost;
                if(!lit.decode(c))std::abort();
                actor_token::check(c,lit);
                ++literal_tests;
            }
        }
    }
    c.r[3]=obj;
    c.r[4]=src;
    c.poll_count=0;
    ppc::wr32_ram(c,obj+132,0);
    for(auto text:{"'missing", "'unterminated after 24 bytes'", "0.1234567890123456789012",
                   "2.", "-1.0", "fX", "text", "if"}) {
        std::memset(ppc::hp(c,src),0,32);
        std::memcpy(ppc::hp(c,src),text,std::strlen(text));
        if(lit.decode(c))std::abort();
    }
    std::memcpy(ppc::hp(c,src),"1.5 ",4);
    if(!lit.decode(c))std::abort();
    ppc::wr32_ram(c,k+24,0);
    if(lit.decode(c))std::abort();
    c.r[4]=sp-32;
    if(lit.decode(c))std::abort();
    std::fprintf(stderr,"[literal] checked %u\n",literal_tests);
    std::fprintf(stderr,"[token] passed %u tests\n",tested);
}
"""


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--self-test', action='store_true')
    parser.add_argument('--counts', action='store_true')
    parser.add_argument('input', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    text = generate(args.input)
    if args.counts:
        text = instrument(text)
    with args.output.open('x') as dest:
        dest.write(text)
        if args.self_test:
            dest.write(SELF_TEST)
