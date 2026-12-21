#pragma once
// The same deterministic source ranks, transforms and shadow meshes as the D3D11 reference.
#include <cstdint>
#include <algorithm>
#include <filesystem>
#include <vector>
#include <fstream>
#include <sstream>
#include <cmath>
#include <stdexcept>
namespace champ::scene {
using Chemin=std::filesystem::path;
constexpr uint32_t largeurOmbres = 2048, lot = 64, decor = 196608;
constexpr uint32_t cellules=4096, centres=136;
struct Adresse {uint32_t rang, cellule;};
inline std::vector<Adresse> grille(){
    // Les huit accents sont des cellules ordinaires, stockées en premier.
    std::vector<Adresse> ids(cellules,{cellules,cellules});
    uint32_t n=0;
    auto ajouter=[&](uint32_t i) {
        if(ids[i].rang!=cellules) return;
        ids[i].rang=n;
        ids[n++].cellule=i;
    };
    for(uint32_t k=0;k<8;++k){
        constexpr uint32_t colonnes[4]={3,10,20,28};
        uint32_t z=((k<4?1:10)+(k&1))*2;
        ajouter(2*colonnes[k&3]+128*z);
    }
    // Une permutation par sous-grille. Le plafond de départ est formé
    // de toutes les lignes et colonnes paires, les suivantes s'intercalent.
    for(uint32_t couche : {0u,3u,1u,2u})
        for(uint32_t j=0;j<1024;++j){
            uint32_t k=(j*461+161+couche*109)&1023;
            ajouter((k%32)*2+(couche&1)+64*((k/32)*2+(couche>>1)));
        }
    if(n!=cellules) throw std::runtime_error("Grille incomplete");
    for(uint32_t i=0;i<cellules;++i)
        if(ids[ids[i].rang].cellule!=i) throw std::runtime_error("Rang non bijectif");
    return ids;
}
constexpr uint32_t sommetsMax = 65535u*64 - decor;

struct Sommet { float x, y, z, nx, ny, nz; };
static_assert(sizeof(Sommet) == 24);
struct Maillage {
    std::vector<Sommet> sommets;
    std::vector<uint32_t> indices;
};
struct Placement { uint32_t pose; float x, z, c, s, echelle; };

static std::vector<Placement> lirePlacement(const Chemin& dossier) {
    std::ifstream fichier(dossier/L"placement.txt");
    if (!fichier) throw std::runtime_error("Ouverture de placement.txt impossible");
    std::vector<Placement> resultats;
    std::string ligne;
    for (uint32_t n = 1; std::getline(fichier, ligne); ++n) {
        if (n == 1 && ligne.rfind("\xef\xbb\xbf", 0) == 0) ligne.erase(0, 3);
        std::istringstream entree(ligne.substr(0, ligne.find('#')));
        entree >> std::ws;
        if (entree.eof()) continue;
        uint32_t i;
        float x, z, degres, e;
        std::string extra;
        if (!(entree >> i >> x >> z >> degres >> e) || (entree >> extra) || i >= 4 ||
            !std::isfinite(x) || !std::isfinite(z) || !std::isfinite(degres) ||
            !std::isfinite(e) || e <= 0)
            throw std::runtime_error("placement.txt invalide, ligne " + std::to_string(n));
        double angle = degres * (3.14159265358979323846 / 180.);
        resultats.push_back({i, x, z, float(std::cos(angle)), float(std::sin(angle)), e});
    }
    if (fichier.bad() || resultats.empty()) throw std::runtime_error("Placement absent ou illisible");
    return resultats;
}

static Maillage lireModele(const Chemin& dossier, const std::string& nom) {
    std::ifstream fichier(dossier/nom, std::ios::binary | std::ios::ate);
    if (!fichier) throw std::runtime_error("Fichier inaccessible " + nom);
    std::streamoff taille = fichier.tellg();
    fichier.seekg(0);
    uint32_t entete[2]{};
    fichier.read(reinterpret_cast<char*>(entete), sizeof entete);
    const uint32_t nv = entete[0], ni = entete[1];
    const size_t octetsV = size_t(nv)*sizeof(Sommet), octetsI = size_t(ni)*sizeof(uint32_t);
    if (!fichier || !nv || !ni || ni%3 || octetsV > UINT32_MAX || octetsI > UINT32_MAX ||
        taille != std::streamoff(sizeof entete + octetsV + octetsI))
        throw std::runtime_error("Entete ou taille invalide " + nom);
    Maillage m;
    m.sommets.resize(nv);
    m.indices.resize(ni);
    fichier.read(reinterpret_cast<char*>(m.sommets.data()), octetsV);
    fichier.read(reinterpret_cast<char*>(m.indices.data()), octetsI);
    if (!fichier || *std::max_element(m.indices.begin(),m.indices.end()) >= nv)
        throw std::runtime_error("Donnees ou indices invalides " + nom);
    return m;
}

static Maillage assembler(const Chemin& dossier, const std::string& prefixe,
                          const std::vector<Placement>& placement) {
    Maillage poses[4];
    for (uint32_t i=0; i<4; ++i) poses[i] = lireModele(dossier,prefixe + std::to_string(i) + ".bin");
    size_t nv = 0, ni = 0;
    for (const Placement& t : placement) {
        nv += poses[t.pose].sommets.size();
        ni += poses[t.pose].indices.size();
    }
    if (nv > UINT32_MAX/sizeof(Sommet) || ni > UINT32_MAX/sizeof(uint32_t))
        throw std::runtime_error("Maillage trop volumineux " + prefixe);
    Maillage resultat;
    resultat.sommets.reserve(nv);
    resultat.indices.reserve(ni);
    for (const Placement& t : placement) {
        const Maillage& pose = poses[t.pose];
        const uint32_t base = uint32_t(resultat.sommets.size());
        for (const Sommet& v : pose.sommets) {
            resultat.sommets.push_back({
                t.x + t.echelle*(v.x*t.c + v.z*t.s), t.echelle*v.y,
                t.z + t.echelle*(v.z*t.c - v.x*t.s),
                v.nx*t.c + v.nz*t.s, v.ny, v.nz*t.c - v.nx*t.s
            });
        }
        for (uint32_t i : pose.indices) resultat.indices.push_back(base+i);
    }
    return resultat;
}
}
