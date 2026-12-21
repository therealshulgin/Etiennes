// DÉFILÉ • Hôte D3D11. Les ressources et Defile.hlsl accompagnent l’exécutable.
// g++ -std=c++17 -O2 -Wall -Wextra -static -municode Defile.cpp -o Defile.exe -ld3d11 -ldxgi -ld3dcompiler_47 -ldxguid -lwindowscodecs -lole32 -luuid -luser32 -lwinmm
#define NOMINMAX
#include <windows.h>
#include <mmsystem.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <climits>
#include <sstream>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <io.h>
#include <fcntl.h>
#include <stdexcept>
#include <string>
#include <vector>
using Microsoft::WRL::ComPtr;
using Chemin = std::filesystem::path;
using Horloge = std::chrono::steady_clock;

static void verifier(HRESULT hr, const char* nom) {
    if (FAILED(hr)) {
        std::cerr << "HRESULT 0x" << std::hex << UINT(hr) << std::dec << " ";
        throw std::runtime_error(nom);
    }
}

struct Param {
    UINT w, h, m;
    float temps;
    UINT ombresOff = 0, indirect = 1, groupe = 0, lotDebut = 0;
    UINT sommets = 0, miroir = 0, reference = 0, uniforme = 0;
};
static_assert(sizeof(Param) == 48);

static Chemin dossierExe() {
    wchar_t exe[32768]{};
    if (!GetModuleFileNameW(nullptr, exe, 32768)) throw std::runtime_error("GetModuleFileNameW");
    return Chemin(exe).parent_path();
}
static UINT option(const wchar_t* nom, UINT maximum = 1) {
    wchar_t valeur[2]{};
    DWORD n = GetEnvironmentVariableW(nom,valeur,2);
    if (!n) return 0;
    if (n != 1 || valeur[0] < L'0' || UINT(valeur[0]-L'0') > maximum)
        throw std::runtime_error("Option DEFILE invalide, voir --help");
    return UINT(valeur[0]-L'0');
}

// Le temps du shader reste dans [0,32[. Conserver la phase en double précision
// pendant la lecture et indexer directement les images pour l'export.
static double phase(double t) {
    t = std::fmod(t, 32.);
    return t < 0. ? t + 32. : t;
}
static float tempsImage(double t) {
    float x = float(phase(t));
    return x >= 32.f ? 0.f : x;
}

constexpr UINT largeurOmbres = 2048, lot = 64, decor = 196608;
constexpr UINT cellules=4096, centres=136;
struct Adresse {UINT rang, cellule;};
static std::vector<Adresse> grille(){
    // Les huit accents sont des cellules ordinaires, stockées en premier.
    std::vector<Adresse> ids(cellules,{cellules,cellules});
    UINT n=0;
    auto ajouter=[&](UINT i) {
        if(ids[i].rang!=cellules) return;
        ids[i].rang=n;
        ids[n++].cellule=i;
    };
    for(UINT k=0;k<8;++k){
        constexpr UINT colonnes[4]={3,10,20,28};
        UINT z=((k<4?1:10)+(k&1))*2;
        ajouter(2*colonnes[k&3]+128*z);
    }
    // Une permutation par sous-grille. Le plafond de départ est formé
    // de toutes les lignes et colonnes paires, les suivantes s'intercalent.
    for(UINT couche : {0u,3u,1u,2u})
        for(UINT j=0;j<1024;++j){
            UINT k=(j*461+161+couche*109)&1023;
            ajouter((k%32)*2+(couche&1)+64*((k/32)*2+(couche>>1)));
        }
    if(n!=cellules) throw std::runtime_error("Grille incomplete");
    for(UINT i=0;i<cellules;++i)
        if(ids[ids[i].rang].cellule!=i) throw std::runtime_error("Rang non bijectif");
    return ids;
}
constexpr UINT sommetsMax = D3D11_CS_DISPATCH_MAX_THREAD_GROUPS_PER_DIMENSION*64 - decor;

struct Sommet { float x, y, z, nx, ny, nz; };
static_assert(sizeof(Sommet) == 24);
struct Maillage {
    std::vector<Sommet> sommets;
    std::vector<UINT> indices;
};
struct Placement { UINT pose; float x, z, c, s, echelle; };

static std::vector<Placement> lirePlacement(const Chemin& dossier) {
    std::ifstream fichier(dossier/L"placement.txt");
    if (!fichier) throw std::runtime_error("Ouverture de placement.txt impossible");
    std::vector<Placement> resultats;
    std::string ligne;
    for (UINT n = 1; std::getline(fichier, ligne); ++n) {
        if (n == 1 && ligne.rfind("\xef\xbb\xbf", 0) == 0) ligne.erase(0, 3);
        std::istringstream entree(ligne.substr(0, ligne.find('#')));
        entree >> std::ws;
        if (entree.eof()) continue;
        UINT i;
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
    UINT entete[2]{};
    fichier.read(reinterpret_cast<char*>(entete), sizeof entete);
    const UINT nv = entete[0], ni = entete[1];
    const size_t octetsV = size_t(nv)*sizeof(Sommet), octetsI = size_t(ni)*sizeof(UINT);
    if (!fichier || !nv || !ni || ni%3 || octetsV > UINT_MAX || octetsI > UINT_MAX ||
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
    for (UINT i=0; i<4; ++i) poses[i] = lireModele(dossier,prefixe + std::to_string(i) + ".bin");
    size_t nv = 0, ni = 0;
    for (const Placement& t : placement) {
        nv += poses[t.pose].sommets.size();
        ni += poses[t.pose].indices.size();
    }
    if (nv > UINT_MAX/sizeof(Sommet) || ni > UINT_MAX/sizeof(UINT))
        throw std::runtime_error("Maillage trop volumineux " + prefixe);
    Maillage resultat;
    resultat.sommets.reserve(nv);
    resultat.indices.reserve(ni);
    for (const Placement& t : placement) {
        const Maillage& pose = poses[t.pose];
        const UINT base = UINT(resultat.sommets.size());
        for (const Sommet& v : pose.sommets) {
            resultat.sommets.push_back({
                t.x + t.echelle*(v.x*t.c + v.z*t.s), t.echelle*v.y,
                t.z + t.echelle*(v.z*t.c - v.x*t.s),
                v.nx*t.c + v.nz*t.s, v.ny, v.nz*t.c - v.nx*t.s
            });
        }
        for (UINT i : pose.indices) resultat.indices.push_back(base+i);
    }
    std::cout << prefixe << "  sommets=" << nv << "  triangles=" << ni/3
              << "  octets VB=" << nv*sizeof(Sommet) << " IB=" << ni*sizeof(UINT) << '\n';
    return resultat;
}

struct Modele {
    ComPtr<ID3D11Buffer> vb, ib;
    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11VertexShader> vs;
    UINT sommets = 0, indices = 0;
};

struct Defile {
    ComPtr<IDXGIFactory1> fabrique;
    ComPtr<ID3D11Device> gpu;
    ComPtr<ID3D11DeviceContext> ctx;
    Modele complet, simplifie;
    ComPtr<ID3D11PixelShader> porcelaine;
    ComPtr<ID3D11ComputeShader> integrer, afficher, direct, rendre;
    ComPtr<ID3D11Texture2D> image;
    ComPtr<ID3D11DepthStencilView> ombresDSV, profondeurDSV;
    ComPtr<ID3D11RenderTargetView> silhouettesRTV;
    ComPtr<ID3D11UnorderedAccessView> eclairageUAV, imageUAV;
    ComPtr<ID3D11ShaderResourceView> ombresSRV, sommetsSRV, eclairageSRV, silhouettesSRV;
    ComPtr<ID3D11SamplerState> comparaison;
    ComPtr<ID3D11Buffer> champ;
    ComPtr<ID3D11ShaderResourceView> champSRV, ordreSRV;
    ComPtr<ID3D11UnorderedAccessView> champUAV;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11Buffer> constantes;

    explicit Defile(const Param& p) {
        verifier(CreateDXGIFactory1(IID_PPV_ARGS(&fabrique)), "CreateDXGIFactory1");
        D3D_FEATURE_LEVEL niveau = D3D_FEATURE_LEVEL_11_0;
        // Préférer la carte NVIDIA. Refuser les périphériques logiciels pour les mesures.
        for (bool nvidia : {true, false}) {
            for (UINT i = 0; !gpu; ++i) {
                ComPtr<IDXGIAdapter1> carte;
                HRESULT hr = fabrique->EnumAdapters1(i, &carte);
                if (hr == DXGI_ERROR_NOT_FOUND) break;
                verifier(hr, "EnumAdapters1");
                DXGI_ADAPTER_DESC1 d{};
                verifier(carte->GetDesc1(&d), "GetDesc1");
                if ((d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) || (d.VendorId == 0x10de) != nvidia) continue;
                if (FAILED(D3D11CreateDevice(carte.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0,
                        &niveau, 1, D3D11_SDK_VERSION, &gpu, nullptr, &ctx))) continue;
                char nom[512]{};
                WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, nom, sizeof nom, nullptr, nullptr);
                std::cout << "GPU " << nom << "  " << p.w << "x" << p.h << "  M=" << p.m
                          << "  t=" << p.temps << " s  ombres=" << (p.ombresOff ? "OFF" : "ON")
                          << "  indirect=" << (p.indirect ? "ON" : "OFF") << "  groupe=" << p.groupe << "\n";
            }
        }
        if (!gpu) throw std::runtime_error("Aucune carte D3D11 materielle disponible");

        const auto dossier = dossierExe();
        const auto placement = lirePlacement(dossier);
        const auto source = dossier / L"Defile.hlsl";
        auto compiler = [&](const char* point, const char* macro, const char* profil) {
            D3D_SHADER_MACRO defs[] = {{macro, "1"}, {nullptr, nullptr}};
            ComPtr<ID3DBlob> code, messages;
            HRESULT hr = D3DCompileFromFile(source.c_str(), defs, D3D_COMPILE_STANDARD_FILE_INCLUDE,
                                           point, profil, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &messages);
            if (messages) std::cerr << static_cast<const char*>(messages->GetBufferPointer());
            verifier(hr, point);
            return code;
        };
        auto calcul = [&](const char* point, const char* macro, ComPtr<ID3D11ComputeShader>& shader) {
            auto code = compiler(point,macro,"cs_5_0");
            verifier(gpu->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&shader),point);
        };
        calcul("Integrer","COMPRESS",integrer);
        calcul("Afficher","AFFICHER",afficher);
        calcul("Direct","DIRECT",direct);
        calcul("Rendre","RENDRE",rendre);
        auto ps = compiler("Porcelaine","MANNEQUIN","ps_5_0");
        verifier(gpu->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,&porcelaine),"Porcelaine");

        auto tampon = [&](UINT octets, UINT usage, const void* donnees, UINT pas = 0) {
            D3D11_BUFFER_DESC b{};
            b.ByteWidth = octets;
            b.BindFlags = usage;
            b.Usage = donnees ? D3D11_USAGE_IMMUTABLE : D3D11_USAGE_DEFAULT;
            if (pas) {
                b.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
                b.StructureByteStride = pas;
            }
            D3D11_SUBRESOURCE_DATA init{donnees, 0, 0};
            ComPtr<ID3D11Buffer> buf;
            verifier(gpu->CreateBuffer(&b,donnees ? &init : nullptr,&buf),"CreateBuffer");
            return buf;
        };
        auto lecture = [&](ID3D11Buffer* buf, UINT n, ComPtr<ID3D11ShaderResourceView>& srv) {
            D3D11_SHADER_RESOURCE_VIEW_DESC d{};
            d.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
            d.Buffer.NumElements = n;
            verifier(gpu->CreateShaderResourceView(buf,&d,&srv),"SRV structure");
        };
        auto modele = [&](Modele& modele, const char* prefixe, const char* point, const char* macro, bool detail) {
            auto vs = compiler(point, macro, "vs_5_0");
            verifier(gpu->CreateVertexShader(vs->GetBufferPointer(),vs->GetBufferSize(),nullptr,&modele.vs),point);
            const D3D11_INPUT_ELEMENT_DESC format[] = {
                {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
                {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,12,D3D11_INPUT_PER_VERTEX_DATA,0}
            };
            verifier(gpu->CreateInputLayout(format,2,vs->GetBufferPointer(),vs->GetBufferSize(),&modele.layout),
                     "CreateInputLayout");
            Maillage m = assembler(dossier,prefixe,placement);
            modele.sommets = UINT(m.sommets.size());
            modele.indices = UINT(m.indices.size());
            if (detail && modele.sommets > sommetsMax)
                throw std::runtime_error("Trop de sommets pour la passe Direct (maximum 3997632)");
            const UINT v = modele.sommets*sizeof(Sommet);
            modele.vb = tampon(v,D3D11_BIND_VERTEX_BUFFER,m.sommets.data());
            modele.ib = tampon(modele.indices*sizeof(UINT),D3D11_BIND_INDEX_BUFFER,m.indices.data());
            if (detail) {
                auto copie = tampon(v,D3D11_BIND_SHADER_RESOURCE,m.sommets.data(),sizeof(Sommet));
                lecture(copie.Get(),modele.sommets,sommetsSRV);
            }
        };
        modele(complet,"pose","Silhouette","MANNEQUIN",true);
        modele(simplifie,"ombre","Ombre","SHADOW",false);

        const UINT n = decor + complet.sommets;
        auto lumiere = tampon(n*16,D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS,nullptr,16);
        lecture(lumiere.Get(),n,eclairageSRV);
        D3D11_UNORDERED_ACCESS_VIEW_DESC u{};
        u.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
        u.Buffer.NumElements = n;
        verifier(gpu->CreateUnorderedAccessView(lumiere.Get(),&u,&eclairageUAV),"UAV Eclairage");

        auto ordre=grille();
        auto indices=tampon(cellules*sizeof(Adresse),D3D11_BIND_SHADER_RESOURCE,ordre.data(),sizeof(Adresse));
        lecture(indices.Get(),cellules,ordreSRV);
        champ=tampon((cellules+centres)*32,D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS,nullptr,32);
        lecture(champ.Get(),cellules+centres,champSRV);
        u.Buffer.NumElements=cellules+centres;
        verifier(gpu->CreateUnorderedAccessView(champ.Get(),&u,&champUAV),"UAV Champ");
        auto texture = [&](UINT w, UINT h, DXGI_FORMAT fmt, UINT flags) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width = w; d.Height = h; d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
            d.Format = fmt; d.BindFlags = flags;
            ComPtr<ID3D11Texture2D> t;
            verifier(gpu->CreateTexture2D(&d,nullptr,&t),"CreateTexture2D");
            return t;
        };
        auto ombres = texture(largeurOmbres,largeurOmbres,DXGI_FORMAT_R16_TYPELESS,
                              D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE);
        D3D11_DEPTH_STENCIL_VIEW_DESC profondeur{};
        profondeur.Format = DXGI_FORMAT_D16_UNORM;
        profondeur.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        verifier(gpu->CreateDepthStencilView(ombres.Get(),&profondeur,&ombresDSV),"DSV Ombre");
        D3D11_SHADER_RESOURCE_VIEW_DESC shadow{};
        shadow.Format = DXGI_FORMAT_R16_UNORM;
        shadow.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        shadow.Texture2D.MipLevels = 1;
        verifier(gpu->CreateShaderResourceView(ombres.Get(),&shadow,&ombresSRV),"SRV Ombre");

        auto profondeurScene = texture(p.w,p.h,DXGI_FORMAT_D32_FLOAT,D3D11_BIND_DEPTH_STENCIL);
        verifier(gpu->CreateDepthStencilView(profondeurScene.Get(),nullptr,&profondeurDSV),"DSV Silhouette");
        auto silhouettes = texture(p.w,p.h,DXGI_FORMAT_R16G16B16A16_FLOAT,
                                   D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE);
        verifier(gpu->CreateRenderTargetView(silhouettes.Get(),nullptr,&silhouettesRTV),"RTV Silhouette");
        verifier(gpu->CreateShaderResourceView(silhouettes.Get(),nullptr,&silhouettesSRV),"SRV Silhouette");
        image = texture(p.w,p.h,DXGI_FORMAT_R8G8B8A8_UNORM,D3D11_BIND_UNORDERED_ACCESS);
        verifier(gpu->CreateUnorderedAccessView(image.Get(),nullptr,&imageUAV),"UAV Rendre");
        D3D11_SAMPLER_DESC s{};
        s.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        s.MaxAnisotropy = 1;
        s.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
        verifier(gpu->CreateSamplerState(&s,&comparaison),"Sampler ombres");
        ctx->CSSetSamplers(0,1,comparaison.GetAddressOf());

        D3D11_RASTERIZER_DESC r{};
        r.FillMode = D3D11_FILL_SOLID;
        r.CullMode = D3D11_CULL_NONE;
        r.DepthClipEnable = TRUE;
        verifier(gpu->CreateRasterizerState(&r,&raster),"Rasterizer");
        ctx->RSSetState(raster.Get());
        ctx->OMSetDepthStencilState(nullptr,0); // Écriture Z, comparaison LESS.
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        D3D11_BUFFER_DESC b{};
        b.ByteWidth = sizeof(Param);
        b.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        b.Usage = D3D11_USAGE_DYNAMIC;
        b.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        verifier(gpu->CreateBuffer(&b,nullptr,&constantes),"Buffer Param");
        ctx->VSSetConstantBuffers(0,1,constantes.GetAddressOf());
        ctx->PSSetConstantBuffers(0,1,constantes.GetAddressOf());
        ctx->CSSetConstantBuffers(0,1,constantes.GetAddressOf());

        const UINT64 ombre = 2ull*largeurOmbres*largeurOmbres, pixels = UINT64(p.w)*p.h;
        const UINT64 maillages = sizeof(Sommet)*(2ull*complet.sommets+simplifie.sommets)
                               + 4ull*(complet.indices+simplifie.indices);
        constexpr UINT octetsChamp=(cellules+centres)*32+cellules*sizeof(Adresse);
        std::cout<<"Champ 64x64  octets="<<octetsChamp<<"  projections="<<(p.groupe==2?1u:p.groupe==1?8u:p.reference?p.m:centres)
                 <<"  reference="<<p.reference<<"  sans_accents="<<(p.uniforme&1)<<"  normalisation="<<(p.uniforme>>1)<<"\n";
        std::cout << "Copies=" << placement.size() << "  octets maillages=" << maillages
                  << " (dont SRV=" << sizeof(Sommet)*complet.sommets << ") ombres=" << ombre
                  << " eclairage=" << n*16 << " silhouettes=" << pixels*8
                  << " profondeur=" << pixels*4 << " image=" << pixels*4 << " constantes=" << sizeof(Param)
                  << " total=" << maillages+ombre+n*16+pixels*16+sizeof(Param)+octetsChamp
                  << " (hors alignement, pilote, presentation et relecture)\n";
    }

    void dessiner(Param p, ID3D11Query* finDirect = nullptr, ID3D11Query* finModeles = nullptr) {
        p.sommets = complet.sommets;
        auto appliquer = [&]() {
            D3D11_MAPPED_SUBRESOURCE ecriture{};
            verifier(ctx->Map(constantes.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&ecriture),"Map Param");
            std::memcpy(ecriture.pData,&p,sizeof p);
            ctx->Unmap(constantes.Get(),0);
        };
        auto geometrie = [&](Modele& m, UINT largeur, UINT hauteur) {
            D3D11_VIEWPORT vue{0.f,0.f,float(largeur),float(hauteur),0.f,1.f};
            ctx->RSSetViewports(1,&vue);
            const UINT pas = sizeof(Sommet), debut = 0;
            ctx->IASetInputLayout(m.layout.Get());
            ctx->IASetVertexBuffers(0,1,m.vb.GetAddressOf(),&pas,&debut);
            ctx->IASetIndexBuffer(m.ib.Get(),DXGI_FORMAT_R32_UINT,0);
            ctx->VSSetShader(m.vs.Get(),nullptr,0);
        };
        ID3D11UnorderedAccessView* videUAV = nullptr;
        ID3D11ShaderResourceView* videSRV[2]{};

        // La même intégration alimente les luminaires, leurs reflets et les ombres.
        appliquer();
        ctx->CSSetShader(integrer.Get(),nullptr,0);
        ctx->CSSetShaderResources(3,1,ordreSRV.GetAddressOf());
        ctx->CSSetUnorderedAccessViews(0,1,champUAV.GetAddressOf(),nullptr);
        ctx->Dispatch(16,8,1);
        ctx->CSSetUnorderedAccessViews(0,1,&videUAV,nullptr);
        ID3D11ShaderResourceView* sources[2]{champSRV.Get(),ordreSRV.Get()};
        ctx->VSSetShaderResources(2,2,sources);
        ctx->CSSetShaderResources(2,2,sources);
        // Chaque lot réutilise la même profondeur et le même tampon de sommes.
        if (p.ombresOff) ctx->ClearDepthStencilView(ombresDSV.Get(),D3D11_CLEAR_DEPTH,1.f,0);
        else geometrie(simplifie,largeurOmbres,largeurOmbres);
        ctx->PSSetShader(nullptr,nullptr,0);
        ctx->CSSetShaderResources(1,1,sommetsSRV.GetAddressOf());
        ctx->CSSetUnorderedAccessViews(0,1,eclairageUAV.GetAddressOf(),nullptr);
        ctx->CSSetShader(afficher.Get(),nullptr,0);
        ctx->Dispatch(16,8,1);
        ctx->CSSetShader(direct.Get(),nullptr,0);
        const UINT budget=p.groupe==2?1u:p.groupe==1?8u:p.reference?p.m:centres;
        for (p.lotDebut=0; p.lotDebut<budget; p.lotDebut+=lot) {
            const UINT instances=std::min(lot,budget-p.lotDebut);
            appliquer();
            if (!p.ombresOff) {
                ctx->ClearDepthStencilView(ombresDSV.Get(),D3D11_CLEAR_DEPTH,1.f,0);
                ctx->OMSetRenderTargets(0,nullptr,ombresDSV.Get());
                ctx->DrawIndexedInstanced(simplifie.indices,instances,0,0,0);
                ctx->OMSetRenderTargets(0,nullptr,nullptr);
            }
            ctx->CSSetShaderResources(0,1,ombresSRV.GetAddressOf());
            ctx->Dispatch((decor+complet.sommets+63)/64,1,1);
            ctx->CSSetShaderResources(0,1,videSRV);
        }
        ctx->CSSetUnorderedAccessViews(0,1,&videUAV,nullptr);
        ctx->CSSetShaderResources(1,1,videSRV);
        if (finDirect) ctx->End(finDirect);

        // Le reflet et le modèle occupent le même tampon de profondeur.
        p.lotDebut = 0;
        geometrie(complet,p.w,p.h);
        const float noir[4]{};
        ctx->ClearRenderTargetView(silhouettesRTV.Get(),noir);
        ctx->ClearDepthStencilView(profondeurDSV.Get(),D3D11_CLEAR_DEPTH,1.f,0);
        ctx->OMSetRenderTargets(1,silhouettesRTV.GetAddressOf(),profondeurDSV.Get());
        ctx->VSSetShaderResources(0,1,eclairageSRV.GetAddressOf());
        ctx->PSSetShader(porcelaine.Get(),nullptr,0);
        for (const UINT reflet : {1u,0u}) {
            p.miroir = reflet;
            appliquer();
            ctx->DrawIndexed(complet.indices,0,0);
        }
        ctx->VSSetShaderResources(0,1,videSRV);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        if (finModeles) ctx->End(finModeles);

        ID3D11ShaderResourceView* entrees[2]{eclairageSRV.Get(),silhouettesSRV.Get()};
        ctx->CSSetShader(rendre.Get(),nullptr,0);
        ctx->CSSetShaderResources(0,2,entrees);
        ctx->CSSetUnorderedAccessViews(0,1,imageUAV.GetAddressOf(),nullptr);
        ctx->Dispatch((p.w+7)/8,(p.h+7)/8,1);
        ctx->CSSetUnorderedAccessViews(0,1,&videUAV,nullptr);
        ctx->CSSetShaderResources(0,2,videSRV);
        ctx->CSSetShaderResources(2,2,videSRV);
        ctx->VSSetShaderResources(2,2,videSRV);
    }

    void mesurer(Param p, int repetitions) {
        auto requete = [&](D3D11_QUERY type) {
            D3D11_QUERY_DESC q{type, 0};
            ComPtr<ID3D11Query> r;
            verifier(gpu->CreateQuery(&q, &r), "CreateQuery");
            return r;
        };
        auto attendre = [&](ID3D11Query* q, auto& resultat) {
            HRESULT etat;
            while ((etat = ctx->GetData(q, &resultat, sizeof resultat, 0)) == S_FALSE) Sleep(1);
            verifier(etat, "GetData");
        };
        auto horloge = requete(D3D11_QUERY_TIMESTAMP_DISJOINT);
        auto debut = requete(D3D11_QUERY_TIMESTAMP), finDirect = requete(D3D11_QUERY_TIMESTAMP);
        auto finModeles = requete(D3D11_QUERY_TIMESTAMP);
        auto fin = requete(D3D11_QUERY_TIMESTAMP);
        std::vector<double> lum, modeles, vue, total;
        int invalides = 0;
        const float cible = p.temps;
        for (int i = -3; i < repetitions; ) {
            // La dernière image correspond exactement à l'instant demandé.
            p.temps = tempsImage(cible - (repetitions-1-std::max(0,i))/60.0);
            ctx->Begin(horloge.Get());
            ctx->End(debut.Get());
            dessiner(p, finDirect.Get(), finModeles.Get());
            ctx->End(fin.Get());
            ctx->End(horloge.Get());
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT h{};
            UINT64 a, b, c, d;
            attendre(horloge.Get(), h);
            attendre(debut.Get(), a); attendre(finDirect.Get(), b);
            attendre(finModeles.Get(), c);
            attendre(fin.Get(), d);
            if (i >= 0) {
                if (h.Disjoint || !h.Frequency || a > b || b > c || c > d) {
                    if (++invalides > 10) throw std::runtime_error("Horloge GPU instable");
                    continue;
                }
                lum.push_back(1000.0*(b-a)/h.Frequency);
                modeles.push_back(1000.0*(c-b)/h.Frequency);
                vue.push_back(1000.0*(d-c)/h.Frequency);
                total.push_back(1000.0*(d-a)/h.Frequency);
            }
            ++i;
        }
        auto bilan = [&](const char* nom, std::vector<double>& t) {
            std::sort(t.begin(), t.end());
            double med = (t[(repetitions-1)/2] + t[repetitions/2])*0.5;
            std::cout << std::fixed << std::setprecision(4) << nom << " mediane=" << med
                      << " ms  p95=" << t[(95*repetitions+99)/100-1] << " ms\n";
        };
        std::cout << "Horodatage GPU, 3 chauffes puis " << repetitions << " mesures, hors copie et PNG\n";
        bilan("Ombres + Direct", lum);
        bilan("Mannequins + reflets", modeles);
        bilan("Rendre", vue); bilan("Ensemble", total);
    }

    std::vector<BYTE> relire(ID3D11Texture2D* tex, UINT octets) {
        D3D11_TEXTURE2D_DESC d{};
        tex->GetDesc(&d);
        d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> copie;
        verifier(gpu->CreateTexture2D(&d, nullptr, &copie), "CreateTexture2D staging");
        ctx->CopyResource(copie.Get(), tex);
        UINT pas = d.Width*octets;
        std::vector<BYTE> dst(size_t(pas)*d.Height);
        D3D11_MAPPED_SUBRESOURCE lecture{};
        verifier(ctx->Map(copie.Get(), 0, D3D11_MAP_READ, 0, &lecture), "Map");
        for (UINT y=0; y<d.Height; ++y)
            std::memcpy(dst.data()+size_t(y)*pas, static_cast<const BYTE*>(lecture.pData)+size_t(y)*lecture.RowPitch, pas);
        ctx->Unmap(copie.Get(), 0);
        return dst;
    }
};

#include "banc.h"
#include "controle.h"

// Progression de 1 à 4096 sans animation préalable de la lumière.
static UINT population(float t) {
    constexpr UINT n[]={1,8,64,256,512,1024,2048,4096};
    UINT i=std::min(7u,UINT(t/4.f));
    float v=std::clamp((t-i*4.f-2.7f)/1.3f,0.f,1.f);
    return UINT(std::round(n[i]+v*v*(3.f-2.f*v)*(float(n[std::min(i+1,7u)])-n[i])));
}

static void png(const wchar_t* nom, const Param& p, std::vector<BYTE> pixels) {
    // Le format BGRA est disponible sur toutes les versions de l'encodeur PNG WIC.
    for (size_t i=0; i<pixels.size(); i+=4) std::swap(pixels[i], pixels[i+2]);
    ComPtr<IWICImagingFactory> f;
    verifier(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)),
             "CoCreateInstance WIC");
    ComPtr<IWICStream> flux;
    verifier(f->CreateStream(&flux), "CreateStream");
    verifier(flux->InitializeFromFilename(nom, GENERIC_WRITE), "Ouverture PNG");
    ComPtr<IWICBitmapEncoder> enc;
    verifier(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc), "CreateEncoder");
    verifier(enc->Initialize(flux.Get(), WICBitmapEncoderNoCache), "Initialize PNG");
    ComPtr<IWICBitmapFrameEncode> frame;
    verifier(enc->CreateNewFrame(&frame, nullptr), "CreateNewFrame");
    verifier(frame->Initialize(nullptr), "Initialize frame");
    verifier(frame->SetSize(p.w, p.h), "SetSize");
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    verifier(frame->SetPixelFormat(&fmt), "SetPixelFormat");
    if (fmt != GUID_WICPixelFormat32bppBGRA) throw std::runtime_error("Format PNG non disponible");
    verifier(frame->WritePixels(p.h, 4*p.w, UINT(pixels.size()), pixels.data()), "WritePixels");
    verifier(frame->Commit(), "Commit frame");
    verifier(enc->Commit(), "Commit PNG");
}

static int entier(const wchar_t* arg, int max) {
    std::wstring s(arg);
    size_t i = 0;
    int n = std::stoi(s, &i);
    if (i != s.size() || n < 1 || n > max) throw std::runtime_error("Entier hors limites");
    return n;
}

struct Commandes {
    bool pause = false;
    UINT m, ombresOff, indirect, groupe;
    UINT reference=0, uniforme=0;
    bool vague=false;
    int vitesse = 2;
    bool musique = false;
    Chemin wav = dossierExe() / L"Defile.wav";
    void basculerMusique() {
        if (musique) {
            PlaySoundW(nullptr, nullptr, 0);
            musique = false;
        } else musique = PlaySoundW(wav.c_str(), nullptr, SND_ASYNC | SND_FILENAME | SND_LOOP | SND_NODEFAULT) != FALSE;
    }
    ~Commandes() { if (musique) basculerMusique(); }
    bool pleinEcran = false;
    RECT ancienne{};
};

static LRESULT CALLBACK fenetre(HWND wnd, UINT msg, WPARAM key, LPARAM info) {
    if (msg == WM_NCCREATE) {
        auto* creation = reinterpret_cast<CREATESTRUCTW*>(info);
        SetWindowLongPtrW(wnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(creation->lpCreateParams));
    }
    auto* c = reinterpret_cast<Commandes*>(GetWindowLongPtrW(wnd,GWLP_USERDATA));
    if (msg == WM_KEYDOWN && c && !(info & (1L<<30))) {
        if (key == VK_ESCAPE) { DestroyWindow(wnd); return 0; }
        if (key == VK_SPACE) { c->pause = !c->pause; return 0; }
        if (key == 'M') { c->vague=false; c->m = c->m<8?8:c->m<64?64:c->m<256?256:c->m<512?512:c->m<1024?1024:c->m<2048?2048:c->m<4096?4096:1; return 0; }
        if (key == 'G') { c->indirect = !c->indirect; return 0; }
        if (key == 'V') { c->vague=!c->vague; return 0; }
        if (key == 'R') { c->reference ^= 1u; return 0; }
        if (key == 'P') { c->uniforme ^= 2u; return 0; }
        if (key == 'A') { c->uniforme ^= 1u; return 0; }
        if (key == 'I') { c->groupe = (c->groupe+1)%3; return 0; }
        if (key == 'O') { c->ombresOff ^= 1u; return 0; }
        if (key == 'B') { c->basculerMusique(); return 0; }
        if (key == VK_ADD || key == VK_OEM_PLUS || key == LOBYTE(VkKeyScanW(L'+'))) {
            c->vitesse = std::min(c->vitesse+1, 3); return 0;
        }
        if (key == VK_SUBTRACT || key == VK_OEM_MINUS || key == LOBYTE(VkKeyScanW(L'-'))) {
            c->vitesse = std::max(c->vitesse-1, 0); return 0;
        }
        if (key == 'F') {
            RECT r{};
            if (!c->pleinEcran) {
                GetWindowRect(wnd, &c->ancienne);
                MONITORINFO m{};
                m.cbSize = sizeof m;
                GetMonitorInfoW(MonitorFromWindow(wnd, MONITOR_DEFAULTTONEAREST), &m);
                r = m.rcMonitor;
            } else r = c->ancienne;
            c->pleinEcran = !c->pleinEcran;
            SetWindowLongPtrW(wnd,GWL_STYLE,(c->pleinEcran ? WS_POPUP :
                (WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX)) | WS_VISIBLE);
            SetWindowPos(wnd,HWND_TOP,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_FRAMECHANGED);
            return 0;
        }
    }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcW(wnd,msg,key,info);
}

static void animer(Defile& a, Param p, bool essai = false) {
    // Fenêtre ajustée au bureau. La texture interne conserve W × H à chaque image.
    WNDCLASSW classe{};
    classe.hInstance = GetModuleHandleW(nullptr);
    classe.lpszClassName = L"DefileD3D11";
    classe.lpfnWndProc = fenetre;
    classe.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    if (!RegisterClassW(&classe)) throw std::runtime_error("RegisterClassW");
    RECT bureau{};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &bureau, 0)) throw std::runtime_error("SPI_GETWORKAREA");
    int w = bureau.right-bureau.left, h = bureau.bottom-bureau.top;
    double echelle = std::min({1.0, 0.94*w/p.w, 0.90*h/p.h});
    RECT r{0,0,LONG(p.w*echelle),LONG(p.h*echelle)};
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    if (!AdjustWindowRect(&r, style, FALSE)) throw std::runtime_error("AdjustWindowRect");
    int largeurFen = r.right-r.left, hauteurFen = r.bottom-r.top;
    const Param initial = p;
    Commandes c{false, p.m, p.ombresOff, p.indirect, p.groupe, p.reference, p.uniforme};
    c.vague=option(L"CHAMP_VAGUE")!=0;
    HWND wnd = CreateWindowExW(0, classe.lpszClassName, L"DÉFILÉ", style,
        bureau.left + (w-largeurFen)/2, bureau.top + (h-hauteurFen)/2, largeurFen, hauteurFen,
        nullptr, nullptr, classe.hInstance, &c);
    if (!wnd) throw std::runtime_error("CreateWindowExW");
    DXGI_SWAP_CHAIN_DESC d{};
    d.BufferDesc.Width = p.w; d.BufferDesc.Height = p.h;
    d.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1; d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.BufferCount = 2; d.OutputWindow = wnd; d.Windowed = TRUE;
    d.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    ComPtr<IDXGISwapChain> chaine;
    verifier(a.fabrique->CreateSwapChain(a.gpu.Get(), &d, &chaine), "CreateSwapChain");
    a.fabrique->MakeWindowAssociation(wnd, DXGI_MWA_NO_ALT_ENTER);
    ComPtr<ID3D11Texture2D> fond;
    verifier(chaine->GetBuffer(0, IID_PPV_ARGS(&fond)), "GetBuffer");
    constexpr double vitesses[] = {.25, .5, 1., 2.};
    auto titre = [&](int ips) {
        constexpr const wchar_t* noms[] = {L"0,25×",L"0,5×",L"1×",L"2×"};
        std::wstring t = std::wstring(c.reference ? L"DÉFILÉ · Référence  " : L"DÉFILÉ · Champ  ") + std::to_wstring(p.w) + L" × " + std::to_wstring(p.h)
            + L"   |   " + std::to_wstring(c.m) + L" sources" + ((c.uniforme&1)?L" sans accents":L"") + ((c.uniforme&2)?L" · normalisées":L" · puissance fixe")
            + (c.groupe == 1 ? L" (8 actives)" : c.groupe == 2 ? L" (1 active)" : L"")
            + (c.indirect ? L"   |   Rebond" : L"   |   Direct")
            + (c.ombresOff ? L"   |   Sans ombres" : L"   |   Avec ombres")
            + L"   |   " + noms[c.vitesse];
        if (c.musique) t += L"   |   Musique";
        if (c.pause) t += L"   |   En pause";
        else if (ips > 0) t += L"   |   " + std::to_wstring(ips) + L" i/s";
        t += L"   |   M  sources    V  montée    R  référence    A  accents    P  puissance    I  isoler    G  rebond    O  ombres    ±  vitesse    B  son    F  plein écran    Espace  pause    Échap  fermer";
        SetWindowTextW(wnd, t.c_str());
    };
    titre(0);
    if (!essai) ShowWindow(wnd, SW_SHOW);
    auto dernier = Horloge::now(), debut = dernier;
    double temps = p.temps;
    bool pause = false, musique = false;
    int vitesse = c.vitesse;
    int compteur = 0, etape = 0;
    while (true) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) return;
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
        if (IsIconic(wnd)) {
            WaitMessage();
            debut = dernier = Horloge::now();
            compteur = 0;
            continue;
        }
        auto maintenant = Horloge::now();
        bool changement = c.pause != pause || c.m != p.m || c.reference!=p.reference || c.uniforme!=p.uniforme || c.indirect != p.indirect || c.groupe != p.groupe ||
                          c.ombresOff != p.ombresOff || vitesse != c.vitesse || musique != c.musique;
        if (!pause && !c.pause) {
            temps = phase(temps + vitesses[vitesse] * std::chrono::duration<double>(maintenant-dernier).count());
            p.temps = tempsImage(temps);
        }
        if(c.vague){
            c.m=population(p.temps);
            changement=changement || c.m!=p.m;
        }
        dernier = maintenant;
        p.reference=c.reference; p.uniforme=c.uniforme;
        p.m = c.m; pause = c.pause; p.indirect = c.indirect; p.groupe = c.groupe; p.ombresOff = c.ombresOff;
        vitesse = c.vitesse; musique = c.musique;
        double duree = std::chrono::duration<double>(maintenant-debut).count();
        if (changement || duree >= 1.0) {
            titre(changement ? 0 : int(compteur/duree + 0.5));
            debut = maintenant;
            compteur = 0;
        }
        // En pause la même image reste présentable après un masquage de la fenêtre.
        if (!pause || changement) {
            a.dessiner(p);
        }
        a.ctx->CopyResource(fond.Get(), a.image.Get());
        HRESULT hr = chaine->Present(1, 0);
        verifier(hr, "Present");
        if (essai) {
            // Tester la chaîne réelle et les commandes de notre fenêtre cachée.
            constexpr WPARAM sequence[] = { 'M', 'G', VK_SPACE, 'O', VK_SUBTRACT, VK_ADD, 'I', 'I', 'I', 'R', 'A', 'P' };
            if (etape == 5 && vitesse != 1) throw std::runtime_error("Echec du ralenti");
            if (etape >= 7 && etape <= 9 && p.groupe != (initial.groupe+etape-6)%3)
                throw std::runtime_error("Echec de la selection des sources");
            if (etape < 12) PostMessageW(wnd, WM_KEYDOWN, sequence[etape], 0);
            else if (etape == 12) {
                if (!pause || p.m == initial.m || p.indirect == initial.indirect ||
                    p.ombresOff == initial.ombresOff || vitesse != 2 || p.reference==initial.reference || (p.uniforme^initial.uniforme)!=3)
                    throw std::runtime_error("Echec des commandes de la demo");
                std::cout << "OK  Direct3D, population, groupes, rebond, ombres, vitesses, pause, reference et accents\n";
                PostMessageW(wnd,WM_KEYDOWN,VK_ESCAPE,0);
            }
            if (++etape > 14) throw std::runtime_error("Echec de la fermeture");
        }
        if (hr == DXGI_STATUS_OCCLUDED || pause) Sleep(25);
        ++compteur;
    }
}

int wmain(int argc, wchar_t** argv) try {
    if (argc > 7 || (argc > 1 && std::wstring(argv[1]) == L"--help")) {
        std::cout << "Defile.exe --banc [M] [t] [reps=140] [W] [H] 7 populations sur 32 s\n"
                  << "Defile.exe --controle [M] [t] [reps] [W] [H] Controle de conservation des flux\n"
                  << "Defile.exe --serie [M] [t] [reps] [W] [H] Rendus pour la comparaison dans le dossier courant\n"
                  << "P normalisation du flux, CHAMP_NORMALISER=1. V montee automatique 1 a 4096 sur 32 s. CHAMP_VAGUE=1 pour --flux ou --live.\n"
                  << "M=1..4096, R reference exhaustive, A sans accents. CHAMP_REFERENCE=1, CHAMP_SANS_ACCENTS=1.\n"
                  << "Defile.exe    Mode interactif 1024 sources, 3840x2160\n"
                  << "Defile.exe image.png [M=1024] [temps=0] [reps=11] [W=3840] [H=2160]\n"
                  << "Defile.exe --live [M=1024] [temps=0] [W=3840] [H=2160]\n"
                  << "Defile.exe --verifier [M=1024] [temps=0] [W=3840] [H=2160]  Test en arriere-plan\n"
                  << "Defile.exe --flux [M=1024] [temps=0] [images=360] [W=3840] [H=2160]  RGBA a 60 i/s\n"
                  << "M sources, I toutes / 8 / 1, G rebond, O ombres, B musique, +/- vitesse (0.25x, 0.5x, 1x, 2x)\n"
                  << "Espace pause, F plein ecran, Echap quitter. Boucle visuelle de 32 secondes a 1x.\n"
                  << "DEFILE_GROUP=0 toutes les sources, 1 les huit plus fortes, 2 une seule.\n"
                  << "DEFILE_DIRECT=1 desactive le rebond. DEFILE_SANS_OMBRES=1 desactive les ombres.\n";
        return argc == 2 ? 0 : 1;
    }
    bool chrono = argc > 1 && std::wstring(argv[1]) == L"--banc";
    bool controle = argc > 1 && std::wstring(argv[1]) == L"--controle";
    bool serie = argc > 1 && std::wstring(argv[1]) == L"--serie";
    bool flux = argc > 1 && std::wstring(argv[1]) == L"--flux";
    bool test = argc > 1 && std::wstring(argv[1]) == L"--verifier";
    bool live = argc < 2 || std::wstring(argv[1]) == L"--live" || test;
    if (live && argc > 6) throw std::runtime_error("--live attend M, temps, W, H");
    if (flux && argc > 7) throw std::runtime_error("--flux attend M, temps, images, W, H");
    if (!flux && !live && !chrono && !controle && !serie && std::wstring(argv[1]).rfind(L"--",0)==0) throw std::runtime_error("Mode inconnu, voir --help");
    if (argc == 1) {
        DWORD pid[2];
        if (GetConsoleProcessList(pid,2)==1) ShowWindow(GetConsoleWindow(),SW_HIDE);
    }
    Param p{3840,2160,1024u,0.f};
    if (argc > 2) p.m = entier(argv[2],4096);

    if (argc > 3) {
        size_t fin = 0;
        double t = std::stod(argv[3], &fin);
        if (argv[3][fin] || !std::isfinite(t)) throw std::runtime_error("Temps invalide");
        p.temps = tempsImage(t);
    }
    int reps = !live && argc > 4 ? entier(argv[4],100000) : (flux ? 360 : chrono?140:11);
    int debutTaille = live ? 4 : 5;
    if (argc > debutTaille) p.w = entier(argv[debutTaille],16384);
    if (argc > debutTaille+1) p.h = entier(argv[debutTaille+1],16384);
    if (live) SetProcessDPIAware();
    verifier(CoInitializeEx(nullptr, COINIT_MULTITHREADED), "CoInitializeEx");
    struct FinCOM { ~FinCOM() { CoUninitialize(); } } finCOM;
    p.indirect = 1u - option(L"DEFILE_DIRECT");
    p.ombresOff = option(L"DEFILE_SANS_OMBRES");
    p.groupe = option(L"DEFILE_GROUP",2);
    p.reference=option(L"CHAMP_REFERENCE");
    p.uniforme=option(L"CHAMP_SANS_ACCENTS")+2*option(L"CHAMP_NORMALISER");
    if (flux) {
        if (_isatty(_fileno(stdout))) throw std::runtime_error("Le flux binaire exige une redirection");
        std::cout.rdbuf(std::cerr.rdbuf());
        _setmode(_fileno(stdout), _O_BINARY);
    }
    Defile a(p);
    if(chrono){
        if(p.groupe || p.reference || p.ombresOff || !p.indirect) throw std::runtime_error("Le banc exige le champ complet avec ombres et rebond");
        banc(a,p,reps);return 0;
    }
    if(controle){verifierFlux(a,p);return 0;}
    if(serie){
        // Inclut deux petits nombres non alignés, les deux puissances
        // extrêmes et un passage où les huit accents sont neutralisés.
        struct Prise {UINT nb; float t; UINT uniforme;};
        constexpr Prise liste[]={{1,2,0},{37,4,0},{512,7,0},{1024,0,0},{1024,17,0},{2048,20,0},
                                {4096,0,0},{4096,8,0},{4096,16,0},{4096,24,0},{4096,6,1},{4096,25,1}};
        for(auto plan:liste){
            p.m=plan.nb; p.temps=plan.t; p.uniforme=plan.uniforme;
            p.groupe=0; p.indirect=1;
            const auto nom=std::to_wstring(p.m)+L"-"+std::to_wstring(UINT(p.temps))+(p.uniforme?L"-u":L"");
            for(UINT ref:{0u,1u}) for(UINT off:{0u,1u}){
                p.reference=ref;p.ombresOff=off;
                a.dessiner(p);
                auto fichier=nom+(ref?L"-ref":L"-champ")+(off?L"-off":L"")+L".png";
                png(fichier.c_str(),p,a.relire(a.image.Get(),4));
            }
            std::wcout<<nom<<std::endl;
        }
        return 0;
    }
    if (live) { animer(a,p,test); return 0; }
    if (flux) {
        // Deux textures de transfert. La carte traite l'image suivante pendant
        // que le tube reçoit la précédente, sans copie supplémentaire côté CPU.
        D3D11_TEXTURE2D_DESC d{};
        a.image->GetDesc(&d);
        d.Usage=D3D11_USAGE_STAGING; d.BindFlags=0; d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> tampon[2];
        for(auto& t : tampon) verifier(a.gpu->CreateTexture2D(&d,nullptr,&t),"Tampon video");
        const bool vague=option(L"CHAMP_VAGUE")!=0;
        const float debut=p.temps;
        for(int i=0;i<=reps;++i) {
            if(i<reps) {
                p.temps=tempsImage(debut+(i%1920)/60.);
                if(vague) p.m=population(p.temps);
                a.dessiner(p);
                a.ctx->CopyResource(tampon[i%2].Get(),a.image.Get());
                a.ctx->Flush();
            }
            if(i==0) continue;
            auto* copie=tampon[(i-1)%2].Get();
            D3D11_MAPPED_SUBRESOURCE lecture{};
            verifier(a.ctx->Map(copie,0,D3D11_MAP_READ,0,&lecture),"Map video");
            bool ok=true;
            size_t ligne=size_t(p.w)*4;
            if(lecture.RowPitch==ligne) ok=fwrite(lecture.pData,ligne,p.h,stdout)==p.h;
            else for(UINT y=0;y<p.h && ok;y++) {
                const auto* src=static_cast<const BYTE*>(lecture.pData)+size_t(y)*lecture.RowPitch;
                ok=fwrite(src,1,ligne,stdout)==ligne;
            }
            a.ctx->Unmap(copie,0);
            if(!ok) throw std::runtime_error("Flux video interrompu");
        }
        if(fflush(stdout)) throw std::runtime_error("Echec de la sortie video");
        return 0;
    }
    a.mesurer(p, reps);
    png(argv[1], p, a.relire(a.image.Get(), 4));
    return 0;
} catch (const std::exception& e) {
    if (argc == 1) MessageBoxA(nullptr, e.what(), "Defile", MB_ICONERROR | MB_OK);
    std::cerr << e.what() << '\n';
    return 1;
}
