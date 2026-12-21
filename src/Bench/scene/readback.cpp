// Réutiliser directement l'assembleur et le shader du banc. Aucun port de
// makeLamp vers une autre bibliothèque mathématique n'intervient dans le CSV.
#define wmain original_defile_main
#include "../../Champ/Defile/Defile.cpp"
#undef wmain

static void extraire(Defile& d, ID3D11Buffer* source, const char* nom) {
    D3D11_BUFFER_DESC b{};
    source->GetDesc(&b);
    b.Usage = D3D11_USAGE_STAGING;
    b.BindFlags = b.MiscFlags = b.StructureByteStride = 0;
    b.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Buffer> copie;
    verifier(d.gpu->CreateBuffer(&b, nullptr, &copie), "CreateBuffer");
    d.ctx->CopyResource(copie.Get(), source);
    D3D11_MAPPED_SUBRESOURCE lecture{};
    verifier(d.ctx->Map(copie.Get(), 0, D3D11_MAP_READ, 0, &lecture), "Map");
    std::ofstream out(nom, std::ios::binary);
    out.write(static_cast<const char*>(lecture.pData), b.ByteWidth);
    d.ctx->Unmap(copie.Get(), 0);
    out.close();
    if (!out) throw std::runtime_error(nom);
}

int wmain() try {
    Param p{64, 36, 4096, 24.f};
    Defile d(p);
    d.dessiner(p);
    d.ctx->ClearState();
    extraire(d, d.champ.Get(), "field.bin");
    extraire(d, d.complet.vb.Get(), "vertices.bin");
    extraire(d, d.complet.ib.Get(), "indices.bin");
    ComPtr<ID3D11Resource> res;
    d.ordreSRV->GetResource(&res);
    ComPtr<ID3D11Buffer> ordre;
    verifier(res.As(&ordre), "Ordre");
    extraire(d, ordre.Get(), "order.bin");
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
