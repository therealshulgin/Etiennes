#include <stddef.h>
#include <stdio.h>
#include "champ.h"

int wmain(int argc, wchar_t** argv){
    ChampContext* ctx = NULL;
    if(argc!=2 || champ_abi()!=1)return 2;
    ChampFrameV1 frame = {sizeof(ChampFrameV1),4096,24.f,0,CHAMP_INDEXED};
    if(champ_create(3840,2160,NULL,&ctx)){fprintf(stderr,"%s\n",champ_error());return 1;}
    int failed=champ_render(ctx,&frame) || champ_save_png(ctx,argv[1]);
    if(failed)fprintf(stderr,"%s\n",champ_error());
    return (champ_destroy(ctx)!=0 || failed) ? 1:0;
}
