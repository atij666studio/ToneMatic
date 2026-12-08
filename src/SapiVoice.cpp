#include "SapiVoice.h"

#ifndef _WIN32
// SAPI is Windows' own: elsewhere there are no voices, and the Vocal Synth says so.
namespace SapiVoice
{
    std::vector<std::wstring> voices()                                                    { return {}; }
    bool speakToWav (const std::wstring&, const std::wstring&, int, int)                 { return false; }
}
#else
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <sapi.h>

namespace SapiVoice
{
namespace
{
    // COM for this thread (JUCE's message thread already has it; RPC_E_CHANGED_MODE is fine).
    struct ComScope
    {
        HRESULT hr = CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED);
        ~ComScope()   { if (SUCCEEDED (hr)) CoUninitialize(); }
    };

    template <typename T> struct Ref
    {
        T* p = nullptr;
        ~Ref()   { if (p != nullptr) p->Release(); }
        T** operator&()   { return &p; }
        T* operator->()   { return p; }
    };

    bool voiceTokens (Ref<IEnumSpObjectTokens>& tokens)
    {
        Ref<ISpObjectTokenCategory> category;

        if (FAILED (CoCreateInstance (CLSID_SpObjectTokenCategory, nullptr, CLSCTX_ALL, IID_ISpObjectTokenCategory, (void**) &category))
             || FAILED (category->SetId (SPCAT_VOICES, FALSE)))
            return false;

        return SUCCEEDED (category->EnumTokens (nullptr, nullptr, &tokens));
    }
}

std::vector<std::wstring> voices()
{
    ComScope com;
    std::vector<std::wstring> names;
    Ref<IEnumSpObjectTokens> tokens;

    if (! voiceTokens (tokens))
        return names;

    ULONG count = 0;
    tokens->GetCount (&count);

    for (ULONG i = 0; i < count; ++i)
    {
        Ref<ISpObjectToken> token;
        WCHAR* name = nullptr;

        if (SUCCEEDED (tokens->Item (i, &token)) && SUCCEEDED (token->GetStringValue (nullptr, &name)) && name != nullptr)
        {
            names.emplace_back (name);
            CoTaskMemFree (name);
        }
    }

    return names;
}

bool speakToWav (const std::wstring& text, const std::wstring& wavPath, int voice, int rate)
{
    ComScope com;
    Ref<ISpVoice> sp;

    if (FAILED (CoCreateInstance (CLSID_SpVoice, nullptr, CLSCTX_ALL, IID_ISpVoice, (void**) &sp)))
        return false;

    if (voice >= 0)
    {
        Ref<IEnumSpObjectTokens> tokens;
        Ref<ISpObjectToken> token;

        if (voiceTokens (tokens) && SUCCEEDED (tokens->Item ((ULONG) voice, &token)))
            sp->SetVoice (token.p);
    }

    WAVEFORMATEX format {};
    format.wFormatTag = WAVE_FORMAT_PCM;
    format.nChannels = 1;
    format.nSamplesPerSec = 22050;
    format.wBitsPerSample = 16;
    format.nBlockAlign = 2;
    format.nAvgBytesPerSec = 44100;

    Ref<ISpStream> stream;

    if (FAILED (CoCreateInstance (CLSID_SpStream, nullptr, CLSCTX_ALL, IID_ISpStream, (void**) &stream))
         || FAILED (stream->BindToFile (wavPath.c_str(), SPFM_CREATE_ALWAYS, &SPDFID_WaveFormatEx, &format, 0)))
        return false;

    sp->SetOutput (stream.p, TRUE);
    sp->SetRate (rate);
    const bool ok = SUCCEEDED (sp->Speak (text.c_str(), SPF_DEFAULT | SPF_IS_NOT_XML, nullptr));
    sp->WaitUntilDone (10000);
    stream->Close();
    return ok;
}
}
#endif
