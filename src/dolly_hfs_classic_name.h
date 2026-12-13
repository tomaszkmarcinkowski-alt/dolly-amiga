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
#endif
