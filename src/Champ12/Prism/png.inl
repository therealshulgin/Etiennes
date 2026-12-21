static void png(const wchar_t* nom, const Params& p, std::vector<BYTE> pixels) {
    // Le format BGRA est disponible sur toutes les versions de l'encodeur PNG WIC.
    for (size_t i=0; i<pixels.size(); i+=4) std::swap(pixels[i], pixels[i+2]);
    ComPtr<IWICImagingFactory> f;
    check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)),
             "CoCreateInstance WIC");
    ComPtr<IWICStream> flux;
    check(f->CreateStream(&flux), "CreateStream");
    check(flux->InitializeFromFilename(nom, GENERIC_WRITE), "Ouverture PNG");
    ComPtr<IWICBitmapEncoder> enc;
    check(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc), "CreateEncoder");
    check(enc->Initialize(flux.Get(), WICBitmapEncoderNoCache), "Initialize PNG");
    ComPtr<IWICBitmapFrameEncode> frame;
    check(enc->CreateNewFrame(&frame, nullptr), "CreateNewFrame");
    check(frame->Initialize(nullptr), "Initialize frame");
    check(frame->SetSize(p.w, p.h), "SetSize");
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    check(frame->SetPixelFormat(&fmt), "SetPixelFormat");
    if (fmt != GUID_WICPixelFormat32bppBGRA) throw std::runtime_error("Format PNG non disponible");
    check(frame->WritePixels(p.h, 4*p.w, UINT(pixels.size()), pixels.data()), "WritePixels");
    check(frame->Commit(), "Commit frame");
    check(enc->Commit(), "Commit PNG");
}

