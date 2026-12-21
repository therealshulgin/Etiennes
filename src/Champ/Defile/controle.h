#pragma once
// Vérification après relecture de la grille réelle produite par Integrer.
// Sommes de référence en double précision dans chaque tuile, y compris
// quand il n'existe qu'une cellule active et aux frontières des sous-grilles.
static void verifierFlux(Defile& a, Param p){
    struct Lampe {float pos[3], on, rgb[3], accent;};
    struct Moment {double rgb[3]{}, xyz[3]{}, poids=0.;};
    static_assert(sizeof(Lampe)==32);
    D3D11_BUFFER_DESC d{};
    d.ByteWidth=(cellules+centres)*sizeof(Lampe);
    d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Buffer> copie;
    verifier(a.gpu->CreateBuffer(&d,nullptr,&copie),"Lecture champ");
    auto ordre=grille();
    p.groupe=0; p.reference=0;
    for(UINT nb:{1u,2u,7u,8u,9u,37u,64u,127u,255u,512u,513u,1023u,1024u,1025u,2048u,3073u,4095u,4096u}){
        p.m=nb;
        a.dessiner(p);
        a.ctx->CopyResource(copie.Get(),a.champ.Get());
        D3D11_MAPPED_SUBRESOURCE lecture{};
        verifier(a.ctx->Map(copie.Get(),0,D3D11_MAP_READ,0,&lecture),"Map champ");
        std::vector<Lampe> buffer(cellules+centres);
        std::memcpy(buffer.data(),lecture.pData,d.ByteWidth);
        a.ctx->Unmap(copie.Get(),0);
        Moment note[centres];
        double somme[3]{}, energie=0., erreur=0., position=0.;
        UINT n=0, combinaisons=0;
        for(auto& l:buffer) {
            for(float q:l.rgb) if(!(q>=0 && std::isfinite(q))) throw std::runtime_error("Emission invalide");
            for(float q:l.pos) if(!std::isfinite(q)) throw std::runtime_error("Position invalide");
        }
        for(UINT i=0;i<cellules;++i){
            const auto& l=buffer[i];
            const UINT r=ordre[i].rang;
            const double w=.2126*l.rgb[0]+.7152*l.rgb[1]+.0722*l.rgb[2];
            if((l.on==1)!=(r<nb) || (w>0)!=(r<nb)) throw std::runtime_error("Cellule active incorrecte");
            n+=UINT(w>0);
            auto& m=note[r<8?r:8+(i%64)/4+(i/512)*16];
            m.poids+=w;
            for(int j=0;j<3;++j) {
                m.rgb[j]+=l.rgb[j]; m.xyz[j]+=w*l.pos[j];somme[j]+=l.rgb[j];
            }
        }
        for(UINT i=0;i<centres;++i){
            const auto& l=buffer[cellules+i];
            const auto& m=note[i];
            combinaisons+=UINT(m.poids>0);
            for(int j=0;j<3;++j) {
                energie+=m.rgb[j];
                erreur+=std::abs(l.rgb[j]-m.rgb[j]);
                if(m.poids>0) position=std::max(position,std::abs(m.xyz[j]/m.poids-l.pos[j]));
            }
        }
        std::cout<<"M="<<nb<<" actives="<<n<<" centres_allumes="<<combinaisons<<" rgb="<<somme[0]<<","<<somme[1]<<","<<somme[2]
                 <<" erreur_L1_relative="<<erreur/energie<<" erreur_position_max="<<position<<"\n";
        if(n!=nb || !(energie>0.) || erreur/energie>1.e-6 || position>1.e-5)
            throw std::runtime_error("Erreur de compression du champ");
    }
}
