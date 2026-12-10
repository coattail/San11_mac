#include <windows.h>
#include <d3d9.h>
#include <cstdio>
#include "window-scale.h"
#ifdef SAN11_BENCHMARK
#include "battle-probe.h"
#endif
using PresentFn = HRESULT (WINAPI*)(IDirect3DDevice9*,const RECT*,const RECT*,HWND,const RGNDATA*);
using ResetFn = HRESULT (WINAPI*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
static PresentFn originalPresent;
static ResetFn originalReset;
static LARGE_INTEGER frequency, lastFrame, reportStart;
static unsigned reportFrames;

static void syncBackBuffer(IDirect3DDevice9* device, HWND window, UINT width, UINT height) {
 IDirect3DSurface9* buffer = nullptr;
 if (SUCCEEDED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &buffer))) {
  D3DSURFACE_DESC desc;
  if (SUCCEEDED(buffer->GetDesc(&desc))) {
   width = desc.Width;
   height = desc.Height;
  }
  buffer->Release();
 }
 UpdateGameWindowResolution(window, width, height);
}

static void useWindowedMode(D3DPRESENT_PARAMETERS& parameters) {
 parameters.Windowed = TRUE;
 parameters.FullScreen_RefreshRateInHz = 0;
}

static HRESULT WINAPI resetGameDevice(IDirect3DDevice9* device, D3DPRESENT_PARAMETERS* parameters) {
 if (!parameters) return originalReset(device, parameters);
 const UINT width = parameters->BackBufferWidth;
 const UINT height = parameters->BackBufferHeight;
 const HWND window = parameters->hDeviceWindow;
 useWindowedMode(*parameters);
 const HRESULT result = originalReset(device, parameters);
 if (SUCCEEDED(result)) syncBackBuffer(device, window, width, height);
 else CancelGameWindowResolutionChange();
 if (FILE* log = std::fopen("display-adapter.log", "a")) {
  std::fprintf(log, "Reset requested %u x %u hr=%08lx\n", width, height, result);
  std::fclose(log);
 }
 return result;
}

static HRESULT WINAPI pacedPresent(IDirect3DDevice9* device,const RECT* src,const RECT* dst,HWND window,const RGNDATA* dirty) {
 LARGE_INTEGER now; QueryPerformanceCounter(&now);
#ifndef SAN11_METAL
 if(lastFrame.QuadPart) {
  LONGLONG remaining=frequency.QuadPart/60-(now.QuadPart-lastFrame.QuadPart);
  if(remaining>0) Sleep((DWORD)((remaining*1000+frequency.QuadPart-1)/frequency.QuadPart));
 }
#endif
 QueryPerformanceCounter(&lastFrame);
#ifdef SAN11_BENCHMARK
 battle_probe::markFrame(device, lastFrame, frequency);
#endif
 RECT scaled;
 if (dst && ScalePresentDestination(window, *dst, scaled)) dst = &scaled;
 HRESULT result=originalPresent(device,src,dst,window,dirty);
 if(!reportStart.QuadPart) reportStart=lastFrame;
 ++reportFrames;
 if(lastFrame.QuadPart-reportStart.QuadPart>=frequency.QuadPart*15) {
  FILE* log=fopen("display-adapter.log","a");
  if(log){fprintf(log,"Frame pacing: %.1f fps (%u frames)\n",(double)reportFrames*frequency.QuadPart/(lastFrame.QuadPart-reportStart.QuadPart),reportFrames);fclose(log);}
  reportFrames=0;reportStart=lastFrame;
 }
 return result;
}
static void enableDeviceHooks(IDirect3DDevice9* device) {
 constexpr unsigned resetSlot = 16, presentSlot = 17;
 constexpr SIZE_T hookBytes = 2 * sizeof(void*);
 auto** table = *reinterpret_cast<void***>(device);
 if (table[presentSlot] == reinterpret_cast<void*>(pacedPresent)) return;
 DWORD protection;
 if (!VirtualProtect(table + resetSlot, hookBytes, PAGE_READWRITE, &protection)) return;
 originalReset = reinterpret_cast<ResetFn>(table[resetSlot]);
 originalPresent = reinterpret_cast<PresentFn>(table[presentSlot]);
 QueryPerformanceFrequency(&frequency);
 InterlockedExchangePointer(table + resetSlot, reinterpret_cast<void*>(resetGameDevice));
 InterlockedExchangePointer(table + presentSlot, reinterpret_cast<void*>(pacedPresent));
 DWORD ignored;
 VirtualProtect(table + resetSlot, hookBytes, protection, &ignored);
}

class Adapter final : public IDirect3D9 {
 IDirect3D9* real;
public:
 Adapter(IDirect3D9* p):real(p){}
 HRESULT WINAPI QueryInterface(REFIID r,void** p){if(r==IID_IUnknown||r==IID_IDirect3D9){*p=this;AddRef();return S_OK;}return real->QueryInterface(r,p);}
 ULONG WINAPI AddRef(){return real->AddRef();}
 ULONG WINAPI Release(){ULONG n=real->Release();if(!n)delete this;return n;}
 HRESULT WINAPI RegisterSoftwareDevice(void*p){return real->RegisterSoftwareDevice(p);}
 UINT WINAPI GetAdapterCount(){return real->GetAdapterCount();}
 HRESULT WINAPI GetAdapterIdentifier(UINT a,DWORD f,D3DADAPTER_IDENTIFIER9*p){return real->GetAdapterIdentifier(a,f,p);}
 UINT WINAPI GetAdapterModeCount(UINT a,D3DFORMAT f){return real->GetAdapterModeCount(a,f)+1;}
 HRESULT WINAPI EnumAdapterModes(UINT a,D3DFORMAT f,UINT m,D3DDISPLAYMODE*p){UINT n=real->GetAdapterModeCount(a,f);if(m==n){p->Width=1024;p->Height=768;p->RefreshRate=60;p->Format=f;return S_OK;}return real->EnumAdapterModes(a,f,m,p);}
 HRESULT WINAPI GetAdapterDisplayMode(UINT a,D3DDISPLAYMODE*p){HRESULT hr=real->GetAdapterDisplayMode(a,p);if(SUCCEEDED(hr)){p->Width=1024;p->Height=768;p->RefreshRate=60;}return hr;}
 HRESULT WINAPI CheckDeviceType(UINT a,D3DDEVTYPE t,D3DFORMAT x,D3DFORMAT y,BOOL w){return real->CheckDeviceType(a,t,x,y,w);}
 HRESULT WINAPI CheckDeviceFormat(UINT a,D3DDEVTYPE t,D3DFORMAT x,DWORD u,D3DRESOURCETYPE r,D3DFORMAT y){return real->CheckDeviceFormat(a,t,x,u,r,y);}
 HRESULT WINAPI CheckDeviceMultiSampleType(UINT a,D3DDEVTYPE t,D3DFORMAT f,BOOL w,D3DMULTISAMPLE_TYPE m,DWORD*q){return real->CheckDeviceMultiSampleType(a,t,f,w,m,q);}
 HRESULT WINAPI CheckDepthStencilMatch(UINT a,D3DDEVTYPE t,D3DFORMAT x,D3DFORMAT y,D3DFORMAT z){return real->CheckDepthStencilMatch(a,t,x,y,z);}
 HRESULT WINAPI CheckDeviceFormatConversion(UINT a,D3DDEVTYPE t,D3DFORMAT x,D3DFORMAT y){return real->CheckDeviceFormatConversion(a,t,x,y);}
 HRESULT WINAPI GetDeviceCaps(UINT a,D3DDEVTYPE t,D3DCAPS9*p){return real->GetDeviceCaps(a,t,p);}
 HMONITOR WINAPI GetAdapterMonitor(UINT a){return real->GetAdapterMonitor(a);}
 HRESULT WINAPI CreateDevice(UINT a,D3DDEVTYPE t,HWND w,DWORD f,D3DPRESENT_PARAMETERS*p,IDirect3DDevice9**d){
  useWindowedMode(*p);
  HRESULT hr=real->CreateDevice(a,t,w,f,p,d);
  if(SUCCEEDED(hr) && d && *d) {
#ifdef SAN11_BENCHMARK
   battle_probe::battleWindow = p->hDeviceWindow ? p->hDeviceWindow : w;
#endif
   syncBackBuffer(*d, p->hDeviceWindow ? p->hDeviceWindow : w, p->BackBufferWidth, p->BackBufferHeight);
   enableDeviceHooks(*d);
  }
  FILE*log=fopen("display-adapter.log","a");if(log){fprintf(log,"CreateDevice %u x %u flags=%lx hr=%lx\n",p->BackBufferWidth,p->BackBufferHeight,f,hr);fclose(log);}return hr;
 }
};
extern "C" __declspec(dllexport) IDirect3D9* WINAPI Direct3DCreate9(UINT v){
#ifdef SAN11_METAL
 const wchar_t* backend = L"d3d9.dll";
#else
 const wchar_t* backend = L"wine-d3d9.dll";
#endif
 HMODULE m=LoadLibraryW(backend); const DWORD error=m ? 0 : GetLastError();
 FILE*lg=fopen("display-adapter.log","a");if(lg){fprintf(lg,"backend=%p error=%lu\n",m,error);fclose(lg);}if(!m)return nullptr;
 auto fn=(IDirect3D9*(WINAPI*)(UINT))GetProcAddress(m,"Direct3DCreate9");if(!fn)return nullptr;
 IDirect3D9*p=fn(v);return p?new Adapter(p):nullptr;
}
