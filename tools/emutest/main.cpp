// Headless PS2 test runner: boots an ELF in the Play! emulator core, saves screenshots at given times.
// usage: ps2test file.elf outprefix t1 [t2 ...]  (wall seconds; the phase of scripted pad input advances after each shot)
// PEEK=hexaddr[,hexaddr...] dumps 40 bytes of EE RAM at each shot (addresses from mips64r5900el-ps2-elf-nm)
#include <GL/glew.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#undef None
#include "PS2VM.h"
#include "DefaultAppConfig.h"
#include "gs/GSH_OpenGL/GSH_OpenGL.h"
#include "ee/PS2OS.h"
#include "iop/IopBios.h"
#include "StdStream.h"
#include <atomic>
#include <mutex>
#include <vector>
#include <thread>
static std::mutex g_mx; static std::vector<uint8_t> g_px; static std::atomic<int> g_flips;
static const int W = 640, H = 448;
#include "PadHandler.h"
static std::atomic<int> g_phase;
class PAD : public CPadHandler {
	void Update(uint8* ram) override {
		int ph = g_phase;
		for(auto* l : m_interfaces) {
			l->SetAxisState(0, PS2::CControllerInfo::ANALOG_LEFT_X, 0x7F, ram);
			// env BTN set: hold left stick forward in phase 1 (BTN=o also holds Circle, BTN=x Cross); unset: right stick right
			l->SetAxisState(0, PS2::CControllerInfo::ANALOG_LEFT_Y, (getenv("BTN") && ph == 1) ? 0x00 : 0x7F, ram);
			l->SetAxisState(0, PS2::CControllerInfo::ANALOG_RIGHT_X, (!getenv("BTN") && ph == 1) ? 0xFF : 0x7F, ram);
			l->SetAxisState(0, PS2::CControllerInfo::ANALOG_RIGHT_Y, 0x7F, ram);
			l->SetButtonState(0, PS2::CControllerInfo::CIRCLE, getenv("BTN") && *getenv("BTN") == 'o', ram);
			l->SetButtonState(0, PS2::CControllerInfo::CROSS, getenv("BTN") && *getenv("BTN") == 'x', ram);
		}
	}
};
class GSH : public CGSH_OpenGL {
	EGLDisplay d; EGLContext c; EGLSurface s;
public:
	GSH() : CGSH_OpenGL(true) {}
	void InitializeImpl() override {
		auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
		d = gpd(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
		if(!eglInitialize(d, 0, 0)) { fprintf(stderr, "egl init fail\n"); exit(2); }
		eglBindAPI(EGL_OPENGL_API);
		EGLint ca[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
		EGLConfig cfg; EGLint n = 0; eglChooseConfig(d, ca, &cfg, 1, &n);
		EGLint sa[] = {EGL_WIDTH, W, EGL_HEIGHT, H, EGL_NONE}; s = eglCreatePbufferSurface(d, cfg, sa);
		EGLint xa[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3, EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
		c = eglCreateContext(d, cfg, EGL_NO_CONTEXT, xa);
		if(!eglMakeCurrent(d, s, s, c)) { fprintf(stderr, "egl ctx fail %x\n", eglGetError()); exit(2); }
		glewExperimental = GL_TRUE; glewInit(); glGetError();
		fprintf(stderr, "GL: %s\n", glGetString(GL_RENDERER));
		CGSH_OpenGL::InitializeImpl();
	}
	void PresentBackbuffer() override {
		std::vector<uint8_t> t(W * H * 3);
		glBindFramebuffer(GL_FRAMEBUFFER, 0); glPixelStorei(GL_PACK_ALIGNMENT, 1);
		glReadPixels(0, 0, W, H, GL_RGB, GL_UNSIGNED_BYTE, t.data());
		std::lock_guard<std::mutex> l(g_mx); g_px.swap(t); g_flips++;
	}
};
int main(int argc, char** argv) {
	CPS2VM vm; vm.Initialize();
	vm.CreateGSHandler([]() { return new GSH(); });
	vm.CreatePadHandler([]() { return new PAD(); });
	CGSHandler::PRESENTATION_PARAMS pp{(uint32)W, (uint32)H, CGSHandler::PRESENTATION_MODE_FILL};
	vm.GetGSHandler()->SetPresentationParams(pp);
	vm.m_ee->m_os->BootFromFile(argv[1]);
	vm.Resume();
	double t = 0;
	for(int i = 3; i < argc; i++) {
		double n = atof(argv[i]);
		std::this_thread::sleep_for(std::chrono::milliseconds((int)((n - t) * 1000))); t = n;
		std::lock_guard<std::mutex> l(g_mx);
		char fn[512]; snprintf(fn, sizeof fn, "%s_%s.ppm", argv[2], argv[i]);
		double sum = 0; for(auto p : g_px) sum += p;
		fprintf(stderr, "t=%s flips=%d mean=%.1f pc=%08x\n", argv[i], (int)g_flips, g_px.empty() ? -1.0 : sum / g_px.size(), vm.m_ee->m_EE.m_State.nPC);
		if(getenv("PEEK")) { std::string e = getenv("PEEK"); size_t p = 0;
			while(p < e.size()) { uint32 a = strtoul(e.c_str() + p, 0, 16); fprintf(stderr, "  [%08x]", a); for(int k = 0; k < 40; k++) fprintf(stderr, " %02x", vm.m_ee->m_ram[a + k]); fprintf(stderr, "\n"); p = e.find(',', p); if(p == std::string::npos) break; p++; } }
		g_phase++;
		if(g_px.empty()) continue;
		FILE* f = fopen(fn, "wb"); fprintf(f, "P6\n%d %d\n255\n", W, H);
		for(int y = H - 1; y >= 0; y--) fwrite(&g_px[y * W * 3], 1, W * 3, f);
		fclose(f);
	}
	fflush(nullptr); _exit(0);
}
