#ifndef DOLLY_HFS_CLASSIC_NAME_H
#define DOLLY_HFS_CLASSIC_NAME_H

/* Byte order observed on the Polish Mac OS 8.1 fixture. ASCII case
 * converts to its uppercase rank; the 18 Polish bytes are independent
 * weights. This is deliberately not a full MacRoman/CE comparator. */
static inline unsigned dolly_classic_name_rank(unsigned ch) {
    static const unsigned char ranks[256]={
        [' ']=1,['-']=2,['.']=3,['0']=4,['1']=5,['2']=6,['3']=7,
        ['4']=8,['5']=9,['6']=10,['7']=11,['8']=12,['9']=13,['A']=14,
        [0x88]=15,[0x8c]=16,['B']=17,['C']=18,[0x8d]=19,['D']=20,['E']=21,
        [0x8f]=22,[0x90]=23,['F']=24,['G']=25,['H']=26,['I']=27,['J']=28,
        ['K']=29,['L']=30,['M']=31,['N']=32,[0x84]=33,['O']=34,[0x97]=35,
        ['P']=36,['Q']=37,['R']=38,['S']=39,['T']=40,['U']=41,['V']=42,
        ['W']=43,['X']=44,['Y']=45,['Z']=46,['_']=47,[0xa2]=48,[0xab]=49,
        [0xb8]=50,[0xc1]=51,[0xc4]=52,[0xe5]=53,[0xe6]=54,[0xee]=55,[0xfb]=56,
        [0xfc]=57,[0xfd]=58,
    };
    if(ch>='a' && ch<='z')ch-='a'-'A';
    return ch<sizeof(ranks)?ranks[ch]:0;
}

/* Only Polish characters represented in Apple's Macintosh Central
 * European encoding. The two forms are accepted because HFS+ stores
 * canonically decomposed names. No compatibility folding is done. */
static inline unsigned dolly_classic_polish_byte(unsigned cp,unsigned next,unsigned *used) {
    static const struct { unsigned short cp,base,mark; unsigned char byte; } map[]={
        {0x104,'A',0x328,0x84},{0x105,'a',0x328,0x88},
        {0x106,'C',0x301,0x8c},{0x107,'c',0x301,0x8d},
        {0x118,'E',0x328,0xa2},{0x119,'e',0x328,0xab},
        {0x141,0,0,0xfc},{0x142,0,0,0xb8},
        {0x143,'N',0x301,0xc1},{0x144,'n',0x301,0xc4},
        {0x0d3,'O',0x301,0xee},{0x0f3,'o',0x301,0x97},
        {0x15a,'S',0x301,0xe5},{0x15b,'s',0x301,0xe6},
        {0x179,'Z',0x301,0x8f},{0x17a,'z',0x301,0x90},
        {0x17b,'Z',0x307,0xfb},{0x17c,'z',0x307,0xfd}
    };
    *used=1;
    for(unsigned i=0;i<sizeof(map)/sizeof(map[0]);++i) {
        if(cp==map[i].cp)return map[i].byte;
        if(map[i].base && cp==map[i].base && next==map[i].mark) {
            *used=2;
            return map[i].byte;
        }
    }
    return cp<128 && dolly_classic_name_rank(cp)?cp:0;
}
/* English Mac OS 8.1: only the measured keys, not all MacRoman. */
static inline unsigned dolly_classic_roman_rank(unsigned ch) {
    static const unsigned char ranks[256]={
        [0x0d]=1,[0x20]=2,[0x21]=3,[0x22]=4,[0x24]=5,[0x26]=6,
        [0x27]=7,[0x28]=8,[0x29]=9,[0x2b]=10,[0x2c]=11,[0x2d]=12,
        [0x2e]=13,[0x2f]=14,[0x30]=15,[0x31]=16,[0x32]=17,[0x33]=18,
        [0x34]=19,[0x35]=20,[0x36]=21,[0x37]=22,[0x38]=23,[0x39]=24,
        [0x3f]=25,[0x41]=26,[0x42]=27,[0x43]=28,[0x82]=29,[0x44]=30,
        [0x45]=31,[0x46]=32,[0x47]=33,[0x48]=34,[0x49]=35,[0x4a]=36,
        [0x4b]=37,[0x4c]=38,[0x4d]=39,[0x4e]=40,[0x84]=41,[0x4f]=42,
        [0x50]=43,[0x51]=44,[0x52]=45,[0x53]=46,[0x54]=47,[0x55]=48,
        [0x56]=49,[0x57]=50,[0x58]=51,[0x59]=52,[0x5a]=53,[0x5f]=54,
        [0xa1]=55,[0xa8]=56,[0xaa]=57,[0xc4]=58,[0xd1]=59,
    };
    if(ch>='a' && ch<='z')ch-='a'-'A';
    if(ch==0x8du)ch=0x82u; /* ç -> Ç */
    if(ch==0x96u)ch=0x84u; /* ñ -> Ñ */
    return ch<sizeof(ranks)?ranks[ch]:0;
}

static inline unsigned dolly_classic_roman_byte(unsigned cp,unsigned next,unsigned *used) {
    static const struct { unsigned short cp,base,mark; unsigned char byte; } map[]={
        {0xc7,'C',0x327,0x82},{0xe7,'c',0x327,0x8d},
        {0xd1,'N',0x303,0x84},{0xf1,'n',0x303,0x96},
        {0xb0,0,0,0xa1},{0xae,0,0,0xa8},{0x2122,0,0,0xaa},
        {0x192,0,0,0xc4},{0x2014,0,0,0xd1}
    };
    *used=1;
    for(unsigned i=0;i<sizeof(map)/sizeof(map[0]);++i) {
        if(cp==map[i].cp)return map[i].byte;
        if(map[i].base && cp==map[i].base && next==map[i].mark) {
            *used=2;
            return map[i].byte;
        }
    }
    return cp<128 && dolly_classic_roman_rank(cp)?cp:0;
}
#endif
