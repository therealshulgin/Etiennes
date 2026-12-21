#pragma once

// Inclure après Defile. Une répétition mesure les sept budgets au même instant.
static void banc(Defile& a, Param p, int repetitions) {
    if (repetitions <= 0) throw std::runtime_error("Nombre de repetitions invalide");
    constexpr int n = 7;
    constexpr UINT sources[n] = {1, 64, 256, 512, 1024, 2048, 4096};
    // Plan de Williams d'ordre impair. Sept permutations cycliques suivies
    // de leurs inverses. En 14 lignes chaque budget occupe deux fois chaque
    // rang et chaque couple orienté de budgets voisins apparaît deux fois.
    constexpr int base[n] = {0, 1, 6, 2, 5, 3, 4};
    auto ordre = [&](int ligne, int rang) {
        const int colonne = (ligne/n)%2 ? n-1-rang : rang;
        return (base[colonne] + ligne%n)%n;
    };
    const double depart = p.temps;
    auto instant = [&](int ligne) {
        return tempsImage(depart + 32.0*ligne/repetitions);
    };
    auto requete = [&](D3D11_QUERY type) {
        D3D11_QUERY_DESC d{type,0};
        ComPtr<ID3D11Query> q;
        verifier(a.gpu->CreateQuery(&d,&q),"CreateQuery banc");
        return q;
    };
    auto attendre = [&](ID3D11Query* q, auto& resultat) {
        HRESULT hr;
        while ((hr = a.ctx->GetData(q,&resultat,sizeof resultat,D3D11_ASYNC_GETDATA_DONOTFLUSH)) == S_FALSE)
            Sleep(1);
        verifier(hr,"GetData banc");
    };
    auto horloge = requete(D3D11_QUERY_TIMESTAMP_DISJOINT);
    ComPtr<ID3D11Query> dates[n][4];
    for (auto& image : dates)
        for (auto& date : image) date = requete(D3D11_QUERY_TIMESTAMP);

    struct Ligne {
        UINT64 frequence, ticks[n][4];
        int essai;
        double duree(int rang, int passe) const {
            const auto* t = ticks[rang];
            const UINT64 delta = passe == 3 ? t[3]-t[0] : t[passe+1]-t[passe];
            return (1000.0*delta)/frequence;
        }
    };
    std::vector<Ligne> resultats(repetitions);
    // Soumettre les sept images avant de lire les requêtes. Les sept temps
    // partagent une horloge et aucun aller-retour CPU ne sépare deux budgets.
    auto mesurer = [&](int ligne, float t, Ligne& r) {
        p.temps = t;
        a.ctx->Begin(horloge.Get());
        for (int j=0; j<n; ++j) {
            p.m = sources[ordre(ligne,j)];
            auto& q = dates[j];
            a.ctx->End(q[0].Get());
            a.dessiner(p,q[1].Get(),q[2].Get());
            a.ctx->End(q[3].Get());
        }
        a.ctx->End(horloge.Get());
        a.ctx->Flush();
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT h{};
        attendre(horloge.Get(),h);
        r.frequence = h.Frequency;
        bool valide = !h.Disjoint && h.Frequency != 0;
        for (int j=0; j<n; ++j) {
            auto& tics = r.ticks[j];
            for (int k=0; k<4; ++k) attendre(dates[j][k].Get(),tics[k]);
            if (tics[0]>=tics[1] || tics[1]>=tics[2] || tics[2]>=tics[3] ||
                (j && tics[0]<r.ticks[j-1][3])) valide = false;
        }
        return valide;
    };

    std::cout << "Banc D3D11 " << p.w << 'x' << p.h << "  ombres=" << !p.ombresOff
              << "  indirect=" << p.indirect << "  groupe=" << p.groupe << "  t0=" << depart
              << " s  periode=32 s  chauffe=24  mesures_par_M=" << repetitions
              << "  cycles_complets=" << repetitions/(2*n) << "  lignes_restantes=" << repetitions%(2*n)
              << "\nTemps GPU hors presentation, transfert et encodage. Aucun filtrage des valeurs extremes.\n"
              << std::flush;
    // Trois images de montée en charge, puis trois séries complètes avec
    // les mêmes requêtes que pendant la mesure. La chauffe est exclue du CSV.
    for (int j=0; j<3; ++j) {
        p.m = sources[n-3+j];
        p.temps = tempsImage(depart + j/60.);
        a.dessiner(p);
    }
    Ligne chauffe{};
    for (int j=0; j<3; ++j) mesurer(j,tempsImage(depart + 8.*(j+1)),chauffe);
    int rejets = 0;
    for (int i=0; i<repetitions; ++i) {
        // En cas d'horloge invalide rejouer la série entière à l'identique.
        // Conserver toutes les durées valides, y compris les ralentissements.
        auto& r = resultats[i];
        r.essai = 1;
        while (!mesurer(i,instant(i),r)) {
            ++rejets;
            if (++r.essai > 10) throw std::runtime_error("Horloge GPU instable pendant le banc");
        }
    }

    // Aucun accès à stdout dans la boucle chronométrée. Chaque durée et le
    // temps total peuvent être recalculés à partir des quatre horodatages.
    const auto flags = std::cout.flags();
    const auto precision = std::cout.precision();
    std::cout << "Series rejetees pour horloge invalide=" << rejets << "\nBEGIN_CSV\n"
              << "sample,slot,t_s,M,shadow_direct_ms,models_ms,render_ms,total_ms,"
                 "frequency_hz,t0_ticks,t1_ticks,t2_ticks,t3_ticks,attempt\n"
              << std::fixed << std::setprecision(9);
    std::vector<double> stats[n][4];
    for (auto& budget : stats)
        for (auto& passe : budget) passe.reserve(repetitions);
    for (int i=0; i<repetitions; ++i) {
        const auto& r = resultats[i];
        for (int j=0; j<n; ++j) {
            const int indice = ordre(i,j);
            std::cout << i << ',' << j << ',' << instant(i) << ',' << sources[indice];
            for (int k=0; k<4; ++k) {
                double ms = r.duree(j,k);
                stats[indice][k].push_back(ms);
                std::cout << ',' << ms;
            }
            std::cout << ',' << r.frequence;
            for (UINT64 date : r.ticks[j]) std::cout << ',' << date;
            std::cout << ',' << r.essai << '\n';
        }
    }
    std::cout << "END_CSV\nMesures GPU en ms, mediane et P95 au rang superieur.\n"
              << std::setprecision(6);
    constexpr const char* noms[] = {"shadow_direct","models","render","total"};
    for (int i=0; i<n; ++i) {
        std::cout << "M=" << sources[i] << "  n=" << repetitions;
        for (int k=0; k<4; ++k) {
            auto& t = stats[i][k];
            std::sort(t.begin(),t.end());
            const size_t taille = t.size();
            const double med = .5*(t[(taille-1)/2] + t[taille/2]);
            std::cout << "  " << noms[k] << "_median=" << med
                      << "  " << noms[k] << "_p95=" << t[(95*taille+99)/100-1];
        }
        std::cout << '\n';
    }
    std::cout.flags(flags);
    std::cout.precision(precision);
    std::cout.flush();
    if (!std::cout) throw std::runtime_error("Ecriture du bilan impossible");
}
