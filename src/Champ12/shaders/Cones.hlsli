// Conservative fixture support in ray-slope space. Camera and planar
// reflection rays start at (0, +/-eye.y, eye.z). At depth D the ray
// passes through (D*slope.x, +/-eye.y + D*slope.y), so a row can be
// rejected before either of the two per-pixel fixture loops runs.
//
// Horizontal slopes in [-1,1) have 1024 bins, vertical slopes in [0,.5)
// have 32. The consumer falls back to all rows outside the domain.
// The tests below use the original lamp records, never an adjacent UAV
// entry still being prepared by another group.
uint2 elevationBits(float y,float z,bool wirePossible){
    // Let v denote vertical separation AFTER the +/- .072 m capsule.
    // Minimizing squared projected distance over horizontal separation
    // gives v^2 / (1 + slope.y^2). At the .115 halo limit even slope=.5
    // has support only within .072 + sqrt(.115*1.25) < .452 m.
    // Additional slack covers rounding in signed height and reflected origin.
    float2 relative=y-float2(eye.y,-eye.y);
    int2 bottom=int2(floor((relative-.454)*(64./z)));
    int2 top=int2(floor((relative+.454)*(64./z)))+1;
    // Wires extend upwards, only on the primary ray.
    if(wirePossible) top.x=32;
    return uint2(rowsFrom(bottom.x)^rowsFrom(top.x),
                 rowsFrom(bottom.y)^rowsFrom(top.y));
}
uint2 endpointBits(uint key,uint row,float z,float x,float wire){
    uint col=key>>1;
    Lamp a=lamps[row*64+col],b=lamps[row*64+col+1];
    bool right=(key&1)+2.*(b.on-a.on)>=.5;
    float active=right?b.on:a.on;
    float2 p=right?b.pos.xy:a.pos.xy;
    return active>0. ? elevationBits(p.y,z,abs(p.x-x)<=wire) : uint2(0,0);
}
uint2 rowBits(uint row,float slope){
    float z=rowZ(row)-eye.z;
    float x=z*slope;
    // Padded half-bin < .016 m for the full room, much smaller than
    // the half-column pitch (.1015625 m). At most two keys can overlap.
    float pad=z/1024.+.0005;
    uint2 keys=uint2(clamp(((x+float2(-pad,pad))/.203125+31.)*2.,0.,125.));
    // In-domain t <= 1.5*D and sqrt(1 - d.x^2) >= 1/sqrt(2).
    float wire=pad+1.415*(.004+clamp(z*1.501*(.67/H),.00085,.03));
    uint2 mask=endpointBits(keys.x,row,z,x,wire);
    if(keys.x!=keys.y) mask|=endpointBits(keys.y,row,z,x,wire);
    return mask;
}

// Transpose each 8x8 bit square in parallel, four squares per uint,
// two ray families per uint2. No wave-size or lane-order assumptions.
void exchangeBits(inout uint2 a,inout uint2 b,uint mask,uint shift){
    uint2 swapBits=((a>>shift)^b)&mask;
    a^=swapBits<<shift;
    b^=swapBits;
}
groupshared uint2 cones[8*8*8];
void buildCones(uint3 group,uint lane) {
    uint x=8*(group.y*16+group.x)+(lane&7);
    float slope=(x+.5)/512.-1.;
    uint2 strips[8];
    [loop] for(uint j=0;j<8;++j)
        strips[j]=rowBits((lane>>3)*8+j,slope);
    [unroll] for(uint i=0;i<4;i++) exchangeBits(strips[i],strips[i+4],0x0f0f0f0fu,4);
    [unroll] for(uint j=0;j<8;j+=4){
        exchangeBits(strips[j],strips[j+2],0x33333333u,2);
        exchangeBits(strips[j+1],strips[j+3],0x33333333u,2);
    }
    [unroll] for(uint k=0;k<8;k+=2) exchangeBits(strips[k],strips[k+1],0x55555555u,1);
    [unroll] for(uint j=0;j<8;++j)
        cones[(lane>>3)*64 + j*8 + (lane&7)]=strips[j];
    GroupMemoryBarrierWithGroupSync();
    // A lane now owns one elevation in each of four octets, gathering
    // eight depth blocks. The consumer reads one uint4 per ray.
    [unroll] for(uint y=0;y<4;y++) {
        uint4 bits=0;
        [unroll] for(uint k=0;k<4;k++){
            uint4 part=uint4(cones[lane+64*k],cones[lane+64*(k+4)]);
            bits|=((part>>(8*y))&255u)<<(8*k);
        }
        plafond[coneAddr(x,(lane>>3)+8*y)]=asfloat(bits.xzyw);
    }
}
