#define XR_USE_PLATFORM_ANDROID
#define XR_USE_GRAPHICS_API_OPENGL_ES

#include <jni.h>
#include <android/bitmap.h>
#include <android/log.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>

#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "LokiKissXr", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "LokiKissXr", __VA_ARGS__)

namespace {

JavaVM* gVm = nullptr;
jobject gActivity = nullptr;
jobject gHost = nullptr;
jmethodID gRender = nullptr;
jmethodID gRenderUi = nullptr;
jmethodID gRenderDepth = nullptr;
jmethodID gPointer = nullptr;
jmethodID gDistance = nullptr;
jmethodID gKissClose = nullptr;
jmethodID gHeat = nullptr;
jmethodID gSpeaking = nullptr;
jmethodID gFaceOffset = nullptr;
jmethodID gFaceShift = nullptr;
jmethodID gReady = nullptr;
jmethodID gFailed = nullptr;

std::atomic<bool> gRunning{false};
std::thread gThread;

struct Swapchain {
    XrSwapchain handle = XR_NULL_HANDLE;
    int32_t width = 0;
    int32_t height = 0;
    std::vector<XrSwapchainImageOpenGLESKHR> images;
    std::vector<GLuint> fbos;
    std::vector<GLuint> depths;
};

XrInstance gInstance = XR_NULL_HANDLE;
XrSystemId gSystem = XR_NULL_SYSTEM_ID;
XrSession gSession = XR_NULL_HANDLE;
XrSpace gLocal = XR_NULL_HANDLE;
XrSpace gView = XR_NULL_HANDLE;
XrSpace gAim = XR_NULL_HANDLE;
XrActionSet gActions = XR_NULL_HANDLE;
XrAction gAimAction = XR_NULL_HANDLE;
XrAction gSelectAction = XR_NULL_HANDLE;
XrAction gAimLeftAction = XR_NULL_HANDLE;
XrAction gSelectLeftAction = XR_NULL_HANDLE;
XrSpace gAimLeft = XR_NULL_HANDLE;
XrPassthroughFB gPassthrough = XR_NULL_HANDLE;
XrPassthroughLayerFB gPassLayer = XR_NULL_HANDLE;
bool gSessionRunning = false;
bool gPassthroughOn = false;

EGLDisplay gDisplay = EGL_NO_DISPLAY;
EGLConfig gConfig = nullptr;
EGLContext gContext = EGL_NO_CONTEXT;
EGLSurface gSurface = EGL_NO_SURFACE;

GLuint gProgram = 0;
GLuint gSolidProgram = 0;
GLint gSolidMvpLoc = -1;
GLuint gVao = 0;
GLuint gVbo = 0;
GLuint gTex = 0;
GLuint gUiTex = 0;
GLint gMvpLoc = -1;
int gTexW = 0;
int gTexH = 0;
int gUiW = 0;
int gUiH = 0;
GLuint gMeshProgram = 0;
GLuint gMeshVao = 0;
GLuint gMeshVbo = 0;
GLuint gMeshIbo = 0;
GLint gMeshMvpLoc = -1;
GLint gMeshModelLoc = -1;
GLsizei gMeshIndexCount = 0;

std::vector<Swapchain> gSwapchains;
std::vector<XrViewConfigurationView> gConfigViews;
std::vector<XrView> gViews;

bool gPlaced = false;
bool gPlacedWithTracking = false;
XrVector3f gAnchor{0.f, 0.f, -1.7f};
XrVector3f gStandPos{0.f, 0.f, -1.7f};
float gAnchorYaw = 0.f;
float gBodyYaw = 0.f;
float gStandDistance = 1.7f;
float gKissAmount = 0.f;
std::atomic<float> gProducerKiss{0.f};
float gFaceFront = 0.08f;
float gLipX = 0.f, gLipY = 0.53f;
bool gHaveLip = false;
float gHeatAmount = 0.f;
float gSpeakAmount = 0.f;
bool gRecenter = false;
XrTime gRecenterAt = 0;
bool gPlaceOnFocus = false;
bool gRestart = false;
bool gExiting = false;
int gStatusLogs = 0;
XrVector3f gHeadPos{0.f, 1.4f, 0.f};
bool gHaveHead = false;
std::vector<float> gMeshRest;
std::vector<uint32_t> gMeshIndices;
uint64_t gMeshHash = 0;
bool gSrgbTarget = true;
bool gSelectDown = false;
float gLastHitX = -1.f;
float gLastHitY = -1.f;
XrPosef gAimPose{};
XrVector3f gRayEnd{0.f, 0.f, -1.f};
bool gRayHit = false;
const float kUiHeight = 1.22f;
// The figure fills kBodyFill of the frame; the frame is scaled so the figure stays 1.49 m tall.
const float kBodyFill = 0.80f;
const float kBodyHeight = 1.62f * 0.92f / kBodyFill;

PFN_xrCreatePassthroughFB xrCreatePassthroughFB_ = nullptr;
PFN_xrDestroyPassthroughFB xrDestroyPassthroughFB_ = nullptr;
PFN_xrPassthroughStartFB xrPassthroughStartFB_ = nullptr;
PFN_xrCreatePassthroughLayerFB xrCreatePassthroughLayerFB_ = nullptr;
PFN_xrDestroyPassthroughLayerFB xrDestroyPassthroughLayerFB_ = nullptr;
PFN_xrPassthroughLayerResumeFB xrPassthroughLayerResumeFB_ = nullptr;

JNIEnv* envAttach(bool* attached) {
    *attached = false;
    if (!gVm) return nullptr;
    JNIEnv* env = nullptr;
    if (gVm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_OK) return env;
    if (gVm->AttachCurrentThread(&env, nullptr) != 0) return nullptr;
    *attached = true;
    return env;
}

void failHost(const char* reason) {
    bool attached = false;
    JNIEnv* env = envAttach(&attached);
    if (env && gHost && gFailed) {
        jstring msg = env->NewStringUTF(reason ? reason : "xr failed");
        env->CallVoidMethod(gHost, gFailed, msg);
        env->DeleteLocalRef(msg);
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    if (attached) gVm->DetachCurrentThread();
}

void readyHost() {
    bool attached = false;
    JNIEnv* env = envAttach(&attached);
    if (env && gHost && gReady) {
        env->CallVoidMethod(gHost, gReady);
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    if (attached) gVm->DetachCurrentThread();
}

float hostDistance() {
    bool attached = false;
    JNIEnv* env = envAttach(&attached);
    float d = 1.7f;
    if (env && gHost && gDistance) {
        d = env->CallFloatMethod(gHost, gDistance);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            d = 1.7f;
        }
    }
    if (attached) gVm->DetachCurrentThread();
    if (d < 0.22f) d = 0.22f;
    if (d > 2.4f) d = 2.4f;
    return d;
}

float hostSigned(jmethodID method, float fallback) {
    bool attached = false;
    JNIEnv* env = envAttach(&attached);
    float v = fallback;
    if (env && gHost && method) {
        v = env->CallFloatMethod(gHost, method);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            v = fallback;
        }
    }
    if (attached) gVm->DetachCurrentThread();
    return v;
}

float hostUnit(jmethodID method, float fallback) {
    bool attached = false;
    JNIEnv* env = envAttach(&attached);
    float v = fallback;
    if (env && gHost && method) {
        v = env->CallFloatMethod(gHost, method);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            v = fallback;
        }
    }
    if (attached) gVm->DetachCurrentThread();
    if (v < 0.f) v = 0.f;
    if (v > 1.f) v = 1.f;
    return v;
}

float hostKissClose() {
    bool attached = false;
    JNIEnv* env = envAttach(&attached);
    float close = 0.f;
    if (env && gHost && gKissClose) {
        close = env->CallFloatMethod(gHost, gKissClose);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            close = 0.f;
        }
    }
    if (attached) gVm->DetachCurrentThread();
    if (close < 0.f) close = 0.f;
    if (close > 1.f) close = 1.f;
    return close;
}

void hostPointer(float x, float y, int action) {
    bool attached = false;
    JNIEnv* env = envAttach(&attached);
    if (env && gHost && gPointer) {
        env->CallVoidMethod(gHost, gPointer, x, y, action);
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    if (attached) gVm->DetachCurrentThread();
}

bool hostFrame(std::vector<uint8_t>& pixels, int& w, int& h) {
    bool attached = false;
    JNIEnv* env = envAttach(&attached);
    bool ok = false;
    if (env && gHost && gRender) {
        int frameH = 2112;
        float kiss = gProducerKiss;
        if (kiss > 0.05f) frameH = 2592;
        if (kiss > 0.40f) frameH = 2880;
        int frameW = frameH * 2 / 3;
        static int loggedH = 0;
        if (loggedH != frameH) {
            loggedH = frameH;
            LOGI("character frame %dx%d kiss %.2f", frameW, frameH, kiss);
        }
        jobject bmp = env->CallObjectMethod(gHost, gRender, frameW, frameH);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            bmp = nullptr;
        }
        if (bmp) {
            AndroidBitmapInfo info{};
            void* src = nullptr;
            if (AndroidBitmap_getInfo(env, bmp, &info) == ANDROID_BITMAP_RESULT_SUCCESS
                    && info.format == ANDROID_BITMAP_FORMAT_RGBA_8888
                    && AndroidBitmap_lockPixels(env, bmp, &src) == ANDROID_BITMAP_RESULT_SUCCESS) {
                w = static_cast<int>(info.width);
                h = static_cast<int>(info.height);
                pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
                const auto* rows = static_cast<const uint8_t*>(src);
                for (int y = 0; y < h; ++y) {
                    const uint8_t* in = rows + static_cast<size_t>(y) * info.stride;
                    uint8_t* out = pixels.data() + static_cast<size_t>(h - 1 - y) * static_cast<size_t>(w) * 4;
                    std::memcpy(out, in, static_cast<size_t>(w) * 4);
                }
                AndroidBitmap_unlockPixels(env, bmp);
                ok = true;
            }
            env->DeleteLocalRef(bmp);
        }
    }
    if (attached) gVm->DetachCurrentThread();
    return ok;
}

bool hostDepth(std::vector<uint8_t>& pixels, int& w, int& h) {
    bool attached = false;
    JNIEnv* env = envAttach(&attached);
    bool ok = false;
    if (env && gHost && gRenderDepth) {
        jobject bmp = env->CallObjectMethod(gHost, gRenderDepth);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            bmp = nullptr;
        }
        if (bmp) {
            AndroidBitmapInfo info{};
            void* src = nullptr;
            if (AndroidBitmap_getInfo(env, bmp, &info) == ANDROID_BITMAP_RESULT_SUCCESS
                    && info.format == ANDROID_BITMAP_FORMAT_RGBA_8888
                    && AndroidBitmap_lockPixels(env, bmp, &src) == ANDROID_BITMAP_RESULT_SUCCESS) {
                w = static_cast<int>(info.width);
                h = static_cast<int>(info.height);
                pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
                const auto* rows = static_cast<const uint8_t*>(src);
                for (int y = 0; y < h; ++y) {
                    std::memcpy(pixels.data() + static_cast<size_t>(h - 1 - y) * static_cast<size_t>(w) * 4,
                            rows + static_cast<size_t>(y) * info.stride, static_cast<size_t>(w) * 4);
                }
                AndroidBitmap_unlockPixels(env, bmp);
                ok = true;
            }
            env->DeleteLocalRef(bmp);
        }
    }
    if (attached) gVm->DetachCurrentThread();
    return ok;
}

bool hostUiFrame(std::vector<uint8_t>& pixels, int& w, int& h) {
    bool attached = false;
    JNIEnv* env = envAttach(&attached);
    bool ok = false;
    if (env && gHost && gRenderUi) {
        jobject bmp = env->CallObjectMethod(gHost, gRenderUi, 960, 1440);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            bmp = nullptr;
        }
        if (bmp) {
            AndroidBitmapInfo info{};
            void* src = nullptr;
            if (AndroidBitmap_getInfo(env, bmp, &info) == ANDROID_BITMAP_RESULT_SUCCESS
                    && info.format == ANDROID_BITMAP_FORMAT_RGBA_8888
                    && AndroidBitmap_lockPixels(env, bmp, &src) == ANDROID_BITMAP_RESULT_SUCCESS) {
                w = static_cast<int>(info.width);
                h = static_cast<int>(info.height);
                static bool loggedInfo = false;
                if (!loggedInfo) {
                    loggedInfo = true;
                    LOGI("bitmap info %dx%d stride %u format %d", w, h, info.stride, info.format);
                }
                pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
                const auto* rows = static_cast<const uint8_t*>(src);
                for (int y = 0; y < h; ++y) {
                    const uint8_t* in = rows + static_cast<size_t>(y) * info.stride;
                    uint8_t* out = pixels.data() + static_cast<size_t>(h - 1 - y) * static_cast<size_t>(w) * 4;
                    std::memcpy(out, in, static_cast<size_t>(w) * 4);
                }
                AndroidBitmap_unlockPixels(env, bmp);
                ok = true;
            }
            env->DeleteLocalRef(bmp);
        }
    }
    if (attached) gVm->DetachCurrentThread();
    return ok;
}

GLuint compileShader(GLenum type, const char* src) {
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(sh, sizeof(log), nullptr, log);
        LOGE("shader %s", log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

bool initGlObjects() {
    const char* vs =
            "#version 300 es\n"
            "uniform mat4 uMvp;\n"
            "layout(location=0) in vec3 aPos;\n"
            "out vec2 vUv;\n"
            "layout(location=1) in vec2 aUv;\n"
            "void main(){ vUv=aUv; gl_Position=uMvp*vec4(aPos,1.0); }\n";
    const char* fs =
            "#version 300 es\n"
            "precision mediump float;\n"
            "in vec2 vUv;\n"
            "uniform sampler2D uTex;\n"
            "out vec4 frag;\n"
            "void main(){ vec4 c=texture(uTex,vUv); if(c.a<0.08) discard;\n"
            "  frag=vec4(min(c.rgb/max(c.a,0.08), vec3(1.0)), c.a); }\n";
    GLuint v = compileShader(GL_VERTEX_SHADER, vs);
    GLuint f = compileShader(GL_FRAGMENT_SHADER, fs);
    if (!v || !f) return false;
    gProgram = glCreateProgram();
    glAttachShader(gProgram, v);
    glAttachShader(gProgram, f);
    glLinkProgram(gProgram);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(gProgram, GL_LINK_STATUS, &ok);
    if (!ok) return false;
    gMvpLoc = glGetUniformLocation(gProgram, "uMvp");
    const char* solidFs =
            "#version 300 es\n"
            "precision mediump float;\n"
            "out vec4 frag;\n"
            "void main(){ frag=vec4(1.0,0.92,0.75,1.0); }\n";
    GLuint sv = compileShader(GL_VERTEX_SHADER, vs);
    GLuint sf = compileShader(GL_FRAGMENT_SHADER, solidFs);
    if (!sv || !sf) return false;
    gSolidProgram = glCreateProgram();
    glAttachShader(gSolidProgram, sv);
    glAttachShader(gSolidProgram, sf);
    glLinkProgram(gSolidProgram);
    glDeleteShader(sv);
    glDeleteShader(sf);
    gSolidMvpLoc = glGetUniformLocation(gSolidProgram, "uMvp");
    const float quad[] = {
            -0.5f, -0.5f, 0.f, 0.f, 0.f,
             0.5f, -0.5f, 0.f, 1.f, 0.f,
            -0.5f,  0.5f, 0.f, 0.f, 1.f,
             0.5f,  0.5f, 0.f, 1.f, 1.f,
    };
    glGenVertexArrays(1, &gVao);
    glGenBuffers(1, &gVbo);
    glBindVertexArray(gVao);
    glBindBuffer(GL_ARRAY_BUFFER, gVbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), reinterpret_cast<void*>(3 * sizeof(float)));
    glBindVertexArray(0);
    auto makeTex = [](GLuint* tex) {
        glGenTextures(1, tex);
        glBindTexture(GL_TEXTURE_2D, *tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    };
    makeTex(&gTex);
    makeTex(&gUiTex);

    const char* meshVs =
            "#version 300 es\n"
            "uniform mat4 uMvp;\n"
            "uniform mat4 uModel;\n"
            "layout(location=0) in vec3 aPos;\n"
            "layout(location=1) in vec3 aNrm;\n"
            "layout(location=2) in vec2 aUv;\n"
            "layout(location=3) in vec4 aCol;\n"
            "out vec3 vN;\n"
            "out vec2 vUv;\n"
            "out vec4 vCol;\n"
            "void main(){\n"
            "  vN=mat3(uModel)*aNrm;\n"
            "  vUv=aUv;\n"
            "  vCol=aCol;\n"
            "  gl_Position=uMvp*vec4(aPos,1.0);\n"
            "}\n";
    const char* meshFs =
            "#version 300 es\n"
            "precision highp float;\n"
            "in vec3 vN;\n"
            "in vec2 vUv;\n"
            "in vec4 vCol;\n"
            "uniform sampler2D uTex;\n"
            "uniform vec3 uLight;\n"
            "out vec4 frag;\n"
            "void main(){\n"
            "  vec3 n=normalize(vN);\n"
            "  vec4 tex=texture(uTex,vUv);\n"
            "  bool front=vCol.a>0.95;\n"
            "  if(tex.a<0.08) discard;\n"
            "  vec3 col=min(tex.rgb/tex.a, vec3(1.0));\n"
            "  vec3 base=front ? col : mix(col*0.45, pow(vCol.rgb, vec3(2.2)), 0.6);\n"
            "  float ndl=max(dot(n, normalize(uLight)), 0.0);\n"
            "  float lit=front ? (0.86+0.18*ndl) : (0.70+0.30*ndl);\n"
            "  frag=vec4(min(base*lit, vec3(1.0)), tex.a);\n"
            "}\n";
    GLuint mv = compileShader(GL_VERTEX_SHADER, meshVs);
    GLuint mf = compileShader(GL_FRAGMENT_SHADER, meshFs);
    if (!mv || !mf) return false;
    gMeshProgram = glCreateProgram();
    glAttachShader(gMeshProgram, mv);
    glAttachShader(gMeshProgram, mf);
    glLinkProgram(gMeshProgram);
    glDeleteShader(mv);
    glDeleteShader(mf);
    GLint meshOk = 0;
    glGetProgramiv(gMeshProgram, GL_LINK_STATUS, &meshOk);
    if (!meshOk) {
        char log[512];
        glGetProgramInfoLog(gMeshProgram, sizeof(log), nullptr, log);
        LOGE("mesh link %s", log);
        return false;
    }
    gMeshMvpLoc = glGetUniformLocation(gMeshProgram, "uMvp");
    gMeshModelLoc = glGetUniformLocation(gMeshProgram, "uModel");
    glGenVertexArrays(1, &gMeshVao);
    glGenBuffers(1, &gMeshVbo);
    glGenBuffers(1, &gMeshIbo);
    glBindVertexArray(gMeshVao);
    glBindBuffer(GL_ARRAY_BUFFER, gMeshVbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gMeshIbo);
    const GLsizei stride = 12 * sizeof(float);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(6 * sizeof(float)));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(8 * sizeof(float)));
    glBindVertexArray(0);
    return true;
}

bool initEgl() {
    gDisplay = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (gDisplay == EGL_NO_DISPLAY) return false;
    if (!eglInitialize(gDisplay, nullptr, nullptr)) return false;
    const EGLint attrs[] = {
            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
            EGL_DEPTH_SIZE, 16, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
            EGL_NONE};
    EGLint n = 0;
    if (!eglChooseConfig(gDisplay, attrs, &gConfig, 1, &n) || n < 1) return false;
    const EGLint ctxAttrs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    gContext = eglCreateContext(gDisplay, gConfig, EGL_NO_CONTEXT, ctxAttrs);
    const EGLint pb[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
    gSurface = eglCreatePbufferSurface(gDisplay, gConfig, pb);
    if (gContext == EGL_NO_CONTEXT || gSurface == EGL_NO_SURFACE) return false;
    if (!eglMakeCurrent(gDisplay, gSurface, gSurface, gContext)) return false;
    return initGlObjects();
}

void destroyEgl() {
    if (gDisplay != EGL_NO_DISPLAY) {
        eglMakeCurrent(gDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (gContext != EGL_NO_CONTEXT) eglDestroyContext(gDisplay, gContext);
        if (gSurface != EGL_NO_SURFACE) eglDestroySurface(gDisplay, gSurface);
        eglTerminate(gDisplay);
    }
    gDisplay = EGL_NO_DISPLAY;
    gContext = EGL_NO_CONTEXT;
    gSurface = EGL_NO_SURFACE;
}

void matIdentity(float* m) {
    std::memset(m, 0, 16 * sizeof(float));
    m[0] = m[5] = m[10] = m[15] = 1.f;
}

void matMul(float* o, const float* a, const float* b) {
    float r[16];
    for (int c = 0; c < 4; ++c) {
        for (int row = 0; row < 4; ++row) {
            r[c * 4 + row] = a[0 * 4 + row] * b[c * 4 + 0] + a[1 * 4 + row] * b[c * 4 + 1]
                    + a[2 * 4 + row] * b[c * 4 + 2] + a[3 * 4 + row] * b[c * 4 + 3];
        }
    }
    std::memcpy(o, r, sizeof(r));
}

XrVector3f qrot(const XrQuaternionf& q, XrVector3f v) {
    XrVector3f u{q.x, q.y, q.z};
    XrVector3f uv{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
    XrVector3f uuv{u.y * uv.z - u.z * uv.y, u.z * uv.x - u.x * uv.z, u.x * uv.y - u.y * uv.x};
    return {v.x + 2.f * (q.w * uv.x + uuv.x), v.y + 2.f * (q.w * uv.y + uuv.y), v.z + 2.f * (q.w * uv.z + uuv.z)};
}

void viewMatrix(const XrPosef& pose, float* m) {
    const XrQuaternionf& q = pose.orientation;
    float x = q.x, y = q.y, z = q.z, w = q.w;
    float r00 = 1 - 2 * (y * y + z * z), r01 = 2 * (x * y - z * w), r02 = 2 * (x * z + y * w);
    float r10 = 2 * (x * y + z * w), r11 = 1 - 2 * (x * x + z * z), r12 = 2 * (y * z - x * w);
    float r20 = 2 * (x * z - y * w), r21 = 2 * (y * z + x * w), r22 = 1 - 2 * (x * x + y * y);
    // inverse rotation is transpose
    m[0] = r00; m[4] = r10; m[8] = r20; m[12] = 0;
    m[1] = r01; m[5] = r11; m[9] = r21; m[13] = 0;
    m[2] = r02; m[6] = r12; m[10] = r22; m[14] = 0;
    m[3] = 0; m[7] = 0; m[11] = 0; m[15] = 1;
    float px = pose.position.x, py = pose.position.y, pz = pose.position.z;
    m[12] = -(m[0] * px + m[4] * py + m[8] * pz);
    m[13] = -(m[1] * px + m[5] * py + m[9] * pz);
    m[14] = -(m[2] * px + m[6] * py + m[10] * pz);
}

void projMatrix(const XrFovf& fov, float nearZ, float farZ, float* m) {
    float l = std::tan(fov.angleLeft), r = std::tan(fov.angleRight);
    float d = std::tan(fov.angleDown), u = std::tan(fov.angleUp);
    std::memset(m, 0, 16 * sizeof(float));
    m[0] = 2.f / (r - l);
    m[5] = 2.f / (u - d);
    m[8] = (r + l) / (r - l);
    m[9] = (u + d) / (u - d);
    m[10] = -(farZ + nearZ) / (farZ - nearZ);
    m[11] = -1.f;
    m[14] = -(2.f * farZ * nearZ) / (farZ - nearZ);
}

void meshModelMatrix(float* m, float yaw, const XrVector3f& pos) {
    float c = std::cos(yaw), s = std::sin(yaw);
    matIdentity(m);
    m[0] = c;
    m[2] = -s;
    m[8] = s;
    m[10] = c;
    m[12] = pos.x;
    m[13] = pos.y;
    m[14] = pos.z;
}

float uiHeight() {
    return kUiHeight * (1.f - 0.58f * gKissAmount);
}

XrVector3f uiAnchor() {
    XrVector3f right{std::cos(gAnchorYaw), 0.f, -std::sin(gAnchorYaw)};
    XrVector3f standPanel{gStandPos.x + right.x * 0.85f, gStandPos.y + 0.30f, gStandPos.z + right.z * 0.85f};
    if (gKissAmount < 0.02f || !gHaveHead) return standPanel;
    XrVector3f fwd{gAnchor.x - gHeadPos.x, 0.f, gAnchor.z - gHeadPos.z};
    float fl = std::sqrt(fwd.x * fwd.x + fwd.z * fwd.z);
    if (fl < 0.05f) fwd = {std::sin(gAnchorYaw), 0.f, std::cos(gAnchorYaw)};
    else {
        fwd.x /= fl;
        fwd.z /= fl;
    }
    // キス中は顔の右下、体より手前に出してボタンを隠さない
    XrVector3f kissPanel{
            gHeadPos.x + fwd.x * 0.22f + right.x * 0.20f,
            gHeadPos.y - 0.14f,
            gHeadPos.z + fwd.z * 0.22f + right.z * 0.20f};
    float t = gKissAmount;
    return {
            standPanel.x + (kissPanel.x - standPanel.x) * t,
            standPanel.y + (kissPanel.y - standPanel.y) * t,
            standPanel.z + (kissPanel.z - standPanel.z) * t};
}

XrVector3f meshAnchor() {
    XrVector3f face{std::sin(gAnchorYaw), 0.f, std::cos(gAnchorYaw)};
    return {gAnchor.x - face.x * 0.26f, gAnchor.y, gAnchor.z - face.z * 0.26f};
}

void modelMatrix(float* m, float yaw, float height, float aspect, const XrVector3f& pos) {
    float c = std::cos(yaw), s = std::sin(yaw);
    float sx = height * aspect, sy = height;
    matIdentity(m);
    m[0] = c * sx;
    m[2] = -s * sx;
    m[5] = sy;
    m[8] = s;
    m[10] = c;
    m[12] = pos.x;
    m[13] = pos.y;
    m[14] = pos.z;
}

bool xrOk(XrResult r, const char* what) {
    if (XR_SUCCEEDED(r)) return true;
    LOGE("%s failed %d", what, r);
    return false;
}

bool createInstance(JNIEnv* env) {
    PFN_xrInitializeLoaderKHR initLoader = nullptr;
    xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrInitializeLoaderKHR", reinterpret_cast<PFN_xrVoidFunction*>(&initLoader));
    if (!initLoader) return false;
    XrLoaderInitInfoAndroidKHR loader{XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR};
    loader.applicationVM = gVm;
    loader.applicationContext = gActivity;
    if (!xrOk(initLoader(reinterpret_cast<XrLoaderInitInfoBaseHeaderKHR*>(&loader)), "loader init")) return false;

    const char* exts[] = {
            XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME,
            XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME,
            XR_FB_PASSTHROUGH_EXTENSION_NAME,
    };
    XrInstanceCreateInfoAndroidKHR androidInfo{XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
    androidInfo.applicationVM = gVm;
    androidInfo.applicationActivity = gActivity;
    XrInstanceCreateInfo ci{XR_TYPE_INSTANCE_CREATE_INFO};
    ci.next = &androidInfo;
    ci.enabledExtensionCount = 3;
    ci.enabledExtensionNames = exts;
    std::strncpy(ci.applicationInfo.applicationName, "LokiKissQuest", XR_MAX_APPLICATION_NAME_SIZE - 1);
    ci.applicationInfo.applicationVersion = 5;
    std::strncpy(ci.applicationInfo.engineName, "loki", XR_MAX_ENGINE_NAME_SIZE - 1);
    ci.applicationInfo.apiVersion = XR_CURRENT_API_VERSION;
    if (!xrOk(xrCreateInstance(&ci, &gInstance), "create instance")) return false;

    XrSystemGetInfo sys{XR_TYPE_SYSTEM_GET_INFO};
    sys.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    return xrOk(xrGetSystem(gInstance, &sys, &gSystem), "get system");
}

bool createSession() {
    PFN_xrGetOpenGLESGraphicsRequirementsKHR getReq = nullptr;
    xrGetInstanceProcAddr(gInstance, "xrGetOpenGLESGraphicsRequirementsKHR", reinterpret_cast<PFN_xrVoidFunction*>(&getReq));
    if (!getReq) return false;
    XrGraphicsRequirementsOpenGLESKHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR};
    if (!xrOk(getReq(gInstance, gSystem, &req), "gles requirements")) return false;

    XrGraphicsBindingOpenGLESAndroidKHR binding{XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR};
    binding.display = gDisplay;
    binding.config = gConfig;
    binding.context = gContext;
    XrSessionCreateInfo sci{XR_TYPE_SESSION_CREATE_INFO};
    sci.next = &binding;
    sci.systemId = gSystem;
    if (!xrOk(xrCreateSession(gInstance, &sci, &gSession), "create session")) return false;

    XrReferenceSpaceCreateInfo local{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    local.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    local.poseInReferenceSpace.orientation.w = 1.f;
    if (!xrOk(xrCreateReferenceSpace(gSession, &local, &gLocal), "local space")) return false;
    XrReferenceSpaceCreateInfo view{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    view.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    view.poseInReferenceSpace.orientation.w = 1.f;
    if (!xrOk(xrCreateReferenceSpace(gSession, &view, &gView), "view space")) return false;

    uint32_t viewCount = 0;
    xrEnumerateViewConfigurationViews(gInstance, gSystem, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &viewCount, nullptr);
    gConfigViews.assign(viewCount, {XR_TYPE_VIEW_CONFIGURATION_VIEW});
    xrEnumerateViewConfigurationViews(gInstance, gSystem, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, viewCount, &viewCount, gConfigViews.data());
    gViews.assign(viewCount, {XR_TYPE_VIEW});

    uint32_t formatCount = 0;
    if (!xrOk(xrEnumerateSwapchainFormats(gSession, 0, &formatCount, nullptr), "swapchain format count") || formatCount == 0) {
        return false;
    }
    std::vector<int64_t> formats(formatCount);
    if (!xrOk(xrEnumerateSwapchainFormats(gSession, formatCount, &formatCount, formats.data()), "swapchain formats")) return false;
    int64_t chosen = formats[0];
    bool picked = false;
    for (uint32_t i = 0; i < formatCount; ++i) {
        LOGI("swapchain format %lld", static_cast<long long>(formats[i]));
        if (!picked && (formats[i] == GL_SRGB8_ALPHA8 || formats[i] == GL_RGBA8 || formats[i] == 0x8C43 || formats[i] == 0x8058)) {
            chosen = formats[i];
            picked = true;
            if (formats[i] == GL_SRGB8_ALPHA8 || formats[i] == 0x8C43) break;
        }
    }
    LOGI("swapchain chosen %lld count %u", static_cast<long long>(chosen), formatCount);
    gSrgbTarget = chosen == GL_SRGB8_ALPHA8;

    gSwapchains.resize(viewCount);
    for (uint32_t i = 0; i < viewCount; ++i) {
        XrSwapchainCreateInfo sci2{XR_TYPE_SWAPCHAIN_CREATE_INFO};
        sci2.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
        sci2.format = chosen;
        sci2.sampleCount = 1;
        sci2.width = gConfigViews[i].recommendedImageRectWidth;
        sci2.height = gConfigViews[i].recommendedImageRectHeight;
        sci2.faceCount = 1;
        sci2.arraySize = 1;
        sci2.mipCount = 1;
        if (!xrOk(xrCreateSwapchain(gSession, &sci2, &gSwapchains[i].handle), "swapchain")) return false;
        gSwapchains[i].width = static_cast<int32_t>(sci2.width);
        gSwapchains[i].height = static_cast<int32_t>(sci2.height);
        uint32_t imageCount = 0;
        xrEnumerateSwapchainImages(gSwapchains[i].handle, 0, &imageCount, nullptr);
        gSwapchains[i].images.assign(imageCount, {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR});
        xrEnumerateSwapchainImages(gSwapchains[i].handle, imageCount, &imageCount,
                reinterpret_cast<XrSwapchainImageBaseHeader*>(gSwapchains[i].images.data()));
        gSwapchains[i].fbos.resize(imageCount);
        gSwapchains[i].depths.resize(imageCount);
        glGenFramebuffers(static_cast<GLsizei>(imageCount), gSwapchains[i].fbos.data());
        glGenRenderbuffers(static_cast<GLsizei>(imageCount), gSwapchains[i].depths.data());
        for (uint32_t n = 0; n < imageCount; ++n) {
            glBindRenderbuffer(GL_RENDERBUFFER, gSwapchains[i].depths[n]);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, gSwapchains[i].width, gSwapchains[i].height);
            glBindFramebuffer(GL_FRAMEBUFFER, gSwapchains[i].fbos[n]);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, gSwapchains[i].images[n].image, 0);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, gSwapchains[i].depths[n]);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    return true;
}

bool createActions() {
    XrActionSetCreateInfo asci{XR_TYPE_ACTION_SET_CREATE_INFO};
    std::strncpy(asci.actionSetName, "gameplay", XR_MAX_ACTION_SET_NAME_SIZE - 1);
    std::strncpy(asci.localizedActionSetName, "Gameplay", XR_MAX_LOCALIZED_ACTION_SET_NAME_SIZE - 1);
    if (!xrOk(xrCreateActionSet(gInstance, &asci, &gActions), "action set")) return false;

    XrActionCreateInfo aim{XR_TYPE_ACTION_CREATE_INFO};
    aim.actionType = XR_ACTION_TYPE_POSE_INPUT;
    std::strncpy(aim.actionName, "aim", XR_MAX_ACTION_NAME_SIZE - 1);
    std::strncpy(aim.localizedActionName, "Aim", XR_MAX_LOCALIZED_ACTION_NAME_SIZE - 1);
    if (!xrOk(xrCreateAction(gActions, &aim, &gAimAction), "aim action")) return false;
    aim.actionName[0] = 0;
    aim.localizedActionName[0] = 0;
    std::strncpy(aim.actionName, "aimleft", XR_MAX_ACTION_NAME_SIZE - 1);
    std::strncpy(aim.localizedActionName, "Aim Left", XR_MAX_LOCALIZED_ACTION_NAME_SIZE - 1);
    if (!xrOk(xrCreateAction(gActions, &aim, &gAimLeftAction), "aim left action")) return false;

    XrActionCreateInfo sel{XR_TYPE_ACTION_CREATE_INFO};
    sel.actionType = XR_ACTION_TYPE_FLOAT_INPUT;
    std::strncpy(sel.actionName, "select", XR_MAX_ACTION_NAME_SIZE - 1);
    std::strncpy(sel.localizedActionName, "Select", XR_MAX_LOCALIZED_ACTION_NAME_SIZE - 1);
    if (!xrOk(xrCreateAction(gActions, &sel, &gSelectAction), "select action")) return false;
    sel.actionName[0] = 0;
    sel.localizedActionName[0] = 0;
    std::strncpy(sel.actionName, "selectleft", XR_MAX_ACTION_NAME_SIZE - 1);
    std::strncpy(sel.localizedActionName, "Select Left", XR_MAX_LOCALIZED_ACTION_NAME_SIZE - 1);
    if (!xrOk(xrCreateAction(gActions, &sel, &gSelectLeftAction), "select left action")) return false;

    auto suggest = [&](const char* profile, const char* aimPath, const char* selectPath, const char* aimLeft, const char* selectLeft) {
        XrPath pProfile, pAim, pSelect, pAimLeft, pSelectLeft;
        xrStringToPath(gInstance, profile, &pProfile);
        xrStringToPath(gInstance, aimPath, &pAim);
        xrStringToPath(gInstance, selectPath, &pSelect);
        xrStringToPath(gInstance, aimLeft, &pAimLeft);
        xrStringToPath(gInstance, selectLeft, &pSelectLeft);
        XrActionSuggestedBinding binds[4] = {
                {gAimAction, pAim}, {gSelectAction, pSelect},
                {gAimLeftAction, pAimLeft}, {gSelectLeftAction, pSelectLeft}};
        XrInteractionProfileSuggestedBinding sb{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
        sb.interactionProfile = pProfile;
        sb.countSuggestedBindings = 4;
        sb.suggestedBindings = binds;
        xrSuggestInteractionProfileBindings(gInstance, &sb);
    };
    suggest("/interaction_profiles/oculus/touch_controller",
            "/user/hand/right/input/aim/pose",
            "/user/hand/right/input/trigger/value",
            "/user/hand/left/input/aim/pose",
            "/user/hand/left/input/trigger/value");
    suggest("/interaction_profiles/khr/simple_controller",
            "/user/hand/right/input/aim/pose",
            "/user/hand/right/input/select/click",
            "/user/hand/left/input/aim/pose",
            "/user/hand/left/input/select/click");

    XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    attach.countActionSets = 1;
    attach.actionSets = &gActions;
    if (!xrOk(xrAttachSessionActionSets(gSession, &attach), "attach actions")) return false;

    XrActionSpaceCreateInfo space{XR_TYPE_ACTION_SPACE_CREATE_INFO};
    space.action = gAimAction;
    space.poseInActionSpace.orientation.w = 1.f;
    if (!xrOk(xrCreateActionSpace(gSession, &space, &gAim), "aim space")) return false;
    space.action = gAimLeftAction;
    return xrOk(xrCreateActionSpace(gSession, &space, &gAimLeft), "aim left space");
}

void startPassthrough() {
    if (gPassthrough && gPassLayer) {
        // Reuse the existing layer when the session resumes.
        if (xrPassthroughLayerResumeFB_) xrPassthroughLayerResumeFB_(gPassLayer);
        gPassthroughOn = true;
        LOGI("passthrough resumed");
        return;
    }
    xrGetInstanceProcAddr(gInstance, "xrCreatePassthroughFB", reinterpret_cast<PFN_xrVoidFunction*>(&xrCreatePassthroughFB_));
    xrGetInstanceProcAddr(gInstance, "xrDestroyPassthroughFB", reinterpret_cast<PFN_xrVoidFunction*>(&xrDestroyPassthroughFB_));
    xrGetInstanceProcAddr(gInstance, "xrPassthroughStartFB", reinterpret_cast<PFN_xrVoidFunction*>(&xrPassthroughStartFB_));
    xrGetInstanceProcAddr(gInstance, "xrCreatePassthroughLayerFB", reinterpret_cast<PFN_xrVoidFunction*>(&xrCreatePassthroughLayerFB_));
    xrGetInstanceProcAddr(gInstance, "xrDestroyPassthroughLayerFB", reinterpret_cast<PFN_xrVoidFunction*>(&xrDestroyPassthroughLayerFB_));
    xrGetInstanceProcAddr(gInstance, "xrPassthroughLayerResumeFB", reinterpret_cast<PFN_xrVoidFunction*>(&xrPassthroughLayerResumeFB_));
    if (!xrCreatePassthroughFB_ || !xrCreatePassthroughLayerFB_ || !xrPassthroughStartFB_) return;
    XrPassthroughCreateInfoFB pci{XR_TYPE_PASSTHROUGH_CREATE_INFO_FB};
    XrResult pr = xrCreatePassthroughFB_(gSession, &pci, &gPassthrough);
    if (!XR_SUCCEEDED(pr)) {
        gPassthrough = XR_NULL_HANDLE;
        LOGI("passthrough create failed %d", pr);
        return;
    }
    XrPassthroughLayerCreateInfoFB lci{XR_TYPE_PASSTHROUGH_LAYER_CREATE_INFO_FB};
    lci.passthrough = gPassthrough;
    lci.purpose = XR_PASSTHROUGH_LAYER_PURPOSE_RECONSTRUCTION_FB;
    pr = xrCreatePassthroughLayerFB_(gSession, &lci, &gPassLayer);
    if (XR_SUCCEEDED(pr)) pr = xrPassthroughStartFB_(gPassthrough);
    if (!XR_SUCCEEDED(pr)) {
        LOGI("passthrough start failed %d", pr);
        if (gPassLayer && xrDestroyPassthroughLayerFB_) xrDestroyPassthroughLayerFB_(gPassLayer);
        if (xrDestroyPassthroughFB_) xrDestroyPassthroughFB_(gPassthrough);
        gPassLayer = XR_NULL_HANDLE;
        gPassthrough = XR_NULL_HANDLE;
        return;
    }
    if (xrPassthroughLayerResumeFB_) xrPassthroughLayerResumeFB_(gPassLayer);
    gPassthroughOn = true;
    LOGI("passthrough on");
}

void resetUploadedTextures();

void pollEvents() {
    XrEventDataBuffer ev{XR_TYPE_EVENT_DATA_BUFFER};
    while (xrPollEvent(gInstance, &ev) == XR_SUCCESS) {
        if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
            auto* s = reinterpret_cast<XrEventDataSessionStateChanged*>(&ev);
            LOGI("session state %d", s->state);
            if (s->state == XR_SESSION_STATE_READY) {
                XrSessionBeginInfo bi{XR_TYPE_SESSION_BEGIN_INFO};
                bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                XrResult br = xrBeginSession(gSession, &bi);
                if (XR_SUCCEEDED(br)) {
                    gSessionRunning = true;
                    resetUploadedTextures();
                    gPlaced = false;
                    gPlacedWithTracking = false;
                    gPlaceOnFocus = true;
                    gStatusLogs = 0;
                    startPassthrough();
                    readyHost();
                } else {
                    LOGE("begin session failed %d", br);
                    gRestart = true;
                    gRunning = false;
                }
            } else if (s->state == XR_SESSION_STATE_FOCUSED) {
                if (gPlaceOnFocus) {
                    gPlaceOnFocus = false;
                    gRecenter = true;
                }
            } else if (s->state == XR_SESSION_STATE_STOPPING) {
                gSessionRunning = false;
                resetUploadedTextures();
                xrEndSession(gSession);
            } else if (s->state == XR_SESSION_STATE_EXITING) {
                gRunning = false;
                gExiting = true;
            } else if (s->state == XR_SESSION_STATE_LOSS_PENDING) {
                gRestart = true;
                gRunning = false;
            }
        } else if (ev.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) {
            gRestart = true;
            gRunning = false;
        } else if (ev.type == XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING) {
            auto* change = reinterpret_cast<XrEventDataReferenceSpaceChangePending*>(&ev);
            if (change->referenceSpaceType == XR_REFERENCE_SPACE_TYPE_LOCAL
                    || change->referenceSpaceType == XR_REFERENCE_SPACE_TYPE_STAGE) {
                // Wait until the new space is in effect before re-placing.
                gRecenterAt = change->changeTime;
                LOGI("recenter requested");
            }
        }
        ev = {XR_TYPE_EVENT_DATA_BUFFER};
    }
}

bool locateHead(XrTime time, XrPosef& pose) {
    XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
    XrResult r = xrLocateSpace(gView, gLocal, time, &loc);
    static bool loggedLocate = false;
    if (!loggedLocate) {
        loggedLocate = true;
        LOGI("locate head result %d flags %llu", r, static_cast<unsigned long long>(loc.locationFlags));
    }
    if (!XR_SUCCEEDED(r)) return false;
    if ((loc.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) == 0) return false;
    if ((loc.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT) == 0) return false;
    pose = loc.pose;
    return true;
}

void updateAnchor(const XrPosef& head, float dt, bool tracked) {
    float want = hostDistance();
    XrVector3f fwd = qrot(head.orientation, {0.f, 0.f, -1.f});
    float flat = std::sqrt(fwd.x * fwd.x + fwd.z * fwd.z);
    if (flat < 0.3f) {
        // Looking nearly straight up or down: take the heading from the top of the head.
        XrVector3f up = qrot(head.orientation, {0.f, 1.f, 0.f});
        float sgn = fwd.y < 0.f ? 1.f : -1.f;
        fwd.x += up.x * sgn;
        fwd.z += up.z * sgn;
        flat = std::sqrt(fwd.x * fwd.x + fwd.z * fwd.z);
    }
    if (flat < 0.05f) {
        fwd.x = 0.f;
        fwd.z = -1.f;
        flat = 1.f;
    }
    fwd.x /= flat;
    fwd.z /= flat;
    if (gRecenter) {
        gPlaced = false;
        gPlacedWithTracking = false;
        gRecenter = false;
    }
    bool justPlaced = false;
    if (!gPlaced || (tracked && !gPlacedWithTracking)) {
        justPlaced = true;
        gStandDistance = want;
        gStandPos.x = head.position.x + fwd.x * gStandDistance;
        gStandPos.z = head.position.z + fwd.z * gStandDistance;
        gStandPos.y = head.position.y - 0.62f;
        gAnchor = gStandPos;
        gPlaced = true;
        gPlacedWithTracking = tracked;
        LOGI("placed loki at %.2f %.2f %.2f tracked %d", gAnchor.x, gAnchor.y, gAnchor.z, tracked ? 1 : 0);
    }
    gHeadPos = head.position;
    gHaveHead = true;
    float dx = gStandPos.x - head.position.x;
    float dz = gStandPos.z - head.position.z;
    float len = std::sqrt(dx * dx + dz * dz);
    if (len < 0.05f) {
        dx = -fwd.x;
        dz = -fwd.z;
        len = 1.f;
    }
    gAnchor = gStandPos;
    gStandDistance = want;
    float closeYaw = std::atan2(-dx, -dz);
    if (gKissAmount > 0.001f || want + 0.05f < std::sqrt(dx * dx + dz * dz)) {
        // 全身のまま、測った唇が相手の口元へ来る位置まで寄る
        float faceOffset = gHaveLip ? gLipY : hostSigned(gFaceOffset, 0.53f);
        faceOffset = std::clamp(faceOffset, 0.20f, 0.90f);
        float faceShift = gHaveLip ? gLipX : hostSigned(gFaceShift, 0.f);
        faceShift = std::clamp(faceShift, -0.45f, 0.45f);
        XrVector3f right{std::cos(closeYaw), 0.f, -std::sin(closeYaw)};
        float closeDist = want;
        if (gKissAmount > 0.001f) {
            float gap = 0.11f;
            if (gKissAmount > 0.92f) {
                static const auto born = std::chrono::steady_clock::now();
                float t = std::chrono::duration<float>(std::chrono::steady_clock::now() - born).count();
                gap -= 0.012f * (0.5f + 0.5f * std::sin(t * 16.5f));
            }
            float faceFront = gFaceFront;
            if (faceFront < 0.04f) faceFront = 0.04f;
            if (faceFront > 0.20f) faceFront = 0.20f;
            closeDist = gap + faceFront;
            closeDist = len + (closeDist - len) * gKissAmount;
        }
        float closeX = head.position.x + dx / len * closeDist - right.x * faceShift;
        float closeZ = head.position.z + dz / len * closeDist - right.z * faceShift;
        float blend = gKissAmount > 0.001f ? gKissAmount : 1.f;
        gAnchor.x = gStandPos.x + (closeX - gStandPos.x) * blend;
        gAnchor.z = gStandPos.z + (closeZ - gStandPos.z) * blend;
        // The user's mouth sits a little below the eyes.
        float closeY = head.position.y - 0.03f - faceOffset;
        gAnchor.y = gStandPos.y + (closeY - gStandPos.y) * gKissAmount;
        static int kissLog = 0;
        if (gKissAmount > 0.85f && (++kissLog % 90) == 1) {
            LOGI("kiss align faceY %.3f headY %.3f dist %.3f front %.3f shift %.3f",
                    gAnchor.y + faceOffset, head.position.y, closeDist, gFaceFront, faceShift);
        }
    }
    float facing = std::atan2(head.position.x - gAnchor.x, head.position.z - gAnchor.z);
    gAnchorYaw = facing;
    // The body keeps its own heading so walking around shows its depth.
    if (justPlaced) gBodyYaw = facing;
    if (gKissAmount > 0.001f) {
        // Face along the approach line so the sideways lip correction lands on the user.
        float diff = std::remainder(closeYaw - gBodyYaw, 6.2831853f);
        float k = gKissAmount > 0.6f ? 1.f : std::min(1.f, dt * (8.f + 20.f * gKissAmount));
        gBodyYaw += diff * k;
        return;
    }
    float diff = std::remainder(facing - gBodyYaw, 6.2831853f);
    float slack = 0.55f;
    if (std::fabs(diff) > slack) {
        float excess = diff - (diff > 0 ? slack : -slack);
        gBodyYaw += excess * std::min(1.f, dt * 2.5f);
    }
}

bool rayHit(const XrPosef& aim, float& u, float& v) {
    XrVector3f origin = aim.position;
    XrVector3f dir = qrot(aim.orientation, {0.f, 0.f, -1.f});
    float yaw = gAnchorYaw;
    XrVector3f normal{std::sin(yaw), 0.f, std::cos(yaw)};
    float denom = dir.x * normal.x + dir.y * normal.y + dir.z * normal.z;
    if (std::fabs(denom) < 1e-4f) return false;
    XrVector3f panel = uiAnchor();
    XrVector3f to{panel.x - origin.x, panel.y - origin.y, panel.z - origin.z};
    float t = (to.x * normal.x + to.y * normal.y + to.z * normal.z) / denom;
    if (t < 0.05f || t > 6.f) return false;
    XrVector3f hit{origin.x + dir.x * t, origin.y + dir.y * t, origin.z + dir.z * t};
    float height = uiHeight();
    float aspect = gUiH > 0 ? static_cast<float>(gUiW) / static_cast<float>(gUiH) : 960.f / 1440.f;
    float width = height * aspect;
    XrVector3f right{std::cos(yaw), 0.f, -std::sin(yaw)};
    XrVector3f rel{hit.x - panel.x, hit.y - panel.y, hit.z - panel.z};
    float lx = rel.x * right.x + rel.z * right.z;
    float ly = rel.y;
    u = lx / width + 0.5f;
    v = 0.5f - ly / height;
    return u >= 0.f && u <= 1.f && v >= 0.f && v <= 1.f;
}

void updatePointer(XrTime time, const XrPosef& head) {
    if (!gActions) return;
    XrActiveActionSet active{gActions, XR_NULL_PATH};
    XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};
    sync.countActiveActionSets = 1;
    sync.activeActionSets = &active;
    xrSyncActions(gSession, &sync);

    auto poseUsable = [](const XrSpaceLocation& loc) {
        const XrQuaternionf& q = loc.pose.orientation;
        float qn = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
        return qn > 0.5f;
    };
    auto locateAim = [&](XrSpace space, XrPosef& pose) {
        if (!space) return false;
        XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
        if (!XR_SUCCEEDED(xrLocateSpace(space, gLocal, time, &loc)) || !poseUsable(loc)) return false;
        pose = loc.pose;
        return true;
    };
    XrPosef aimPose = head;
    bool haveAim = locateAim(gAim, aimPose);
    XrPosef leftPose{};
    bool haveLeft = locateAim(gAimLeft, leftPose);
    float u = 0.f, v = 0.f;
    bool hit = haveAim && rayHit(aimPose, u, v);
    if (!hit && haveLeft && rayHit(leftPose, u, v)) {
        aimPose = leftPose;
        haveAim = true;
        hit = true;
    }
    if (!haveAim && !haveLeft) {
        aimPose = head;
        hit = rayHit(aimPose, u, v);
    }
    gAimPose = aimPose;
    XrVector3f dir = qrot(aimPose.orientation, {0.f, 0.f, -1.f});
    gRayEnd = {aimPose.position.x + dir.x * 2.2f, aimPose.position.y + dir.y * 2.2f, aimPose.position.z + dir.z * 2.2f};
    gRayHit = hit;
    float px = hit ? u * static_cast<float>(gUiW > 0 ? gUiW : 960) : -1.f;
    float py = hit ? v * static_cast<float>(gUiH > 0 ? gUiH : 1440) : -1.f;
    if (hit) {
        gLastHitX = px;
        gLastHitY = py;
        XrVector3f panel = uiAnchor();
        float height = uiHeight();
        float aspect = gUiH > 0 ? static_cast<float>(gUiW) / static_cast<float>(gUiH) : 960.f / 1440.f;
        float width = height * aspect;
        XrVector3f right{std::cos(gAnchorYaw), 0.f, -std::sin(gAnchorYaw)};
        float lx = (u - 0.5f) * width;
        float ly = (0.5f - v) * height;
        gRayEnd = {panel.x + right.x * lx, panel.y + ly, panel.z + right.z * lx};
        hostPointer(px, py, 0);
    } else {
        hostPointer(-1.f, -1.f, 0);
    }

    auto selectDown = [&](XrAction action) {
        if (!action) return false;
        XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO};
        gi.action = action;
        XrActionStateFloat st{XR_TYPE_ACTION_STATE_FLOAT};
        if (XR_SUCCEEDED(xrGetActionStateFloat(gSession, &gi, &st)) && st.isActive && st.currentState > 0.65f) return true;
        XrActionStateBoolean sb{XR_TYPE_ACTION_STATE_BOOLEAN};
        return XR_SUCCEEDED(xrGetActionStateBoolean(gSession, &gi, &sb)) && sb.isActive && sb.currentState;
    };
    bool down = selectDown(gSelectAction) || selectDown(gSelectLeftAction);
    if (down && !gSelectDown && gLastHitX >= 0.f) hostPointer(gLastHitX, gLastHitY, 1);
    if (!down && gSelectDown && gLastHitX >= 0.f) hostPointer(gLastHitX, gLastHitY, 2);
    if (!hit && !down) gLastHitX = gLastHitY = -1.f;
    gSelectDown = down;
}

void makeTexture(GLuint* tex) {
    if (*tex && glIsTexture(*tex)) glDeleteTextures(1, tex);
    *tex = 0;
    glGenTextures(1, tex);
    glBindTexture(GL_TEXTURE_2D, *tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

void resetUploadedTextures() {
    if (!glIsTexture(gTex)) makeTexture(&gTex);
    if (!glIsTexture(gUiTex)) makeTexture(&gUiTex);
    gTexW = gTexH = 0;
    gUiW = gUiH = 0;
    gMeshHash = 0;
    gMeshRest.clear();
    gMeshIndexCount = 0;
}

void uploadTexture(GLuint& tex, int& tw, int& th, const std::vector<uint8_t>& pixels, int w, int h) {
    if (!tex || !glIsTexture(tex)) {
        makeTexture(&tex);
        tw = 0;
        th = 0;
    }
    glBindTexture(GL_TEXTURE_2D, tex);
    if (w != tw || h != th) {
        glTexImage2D(GL_TEXTURE_2D, 0, gSrgbTarget ? GL_SRGB8_ALPHA8 : GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        tw = w;
        th = h;
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    }
    glGenerateMipmap(GL_TEXTURE_2D);
}

void pushVert(std::vector<float>& verts, float x, float y, float z, float nx, float ny, float nz,
        float u, float v, float r, float g, float b, float a) {
    verts.push_back(x);
    verts.push_back(y);
    verts.push_back(z);
    verts.push_back(nx);
    verts.push_back(ny);
    verts.push_back(nz);
    verts.push_back(u);
    verts.push_back(v);
    verts.push_back(r);
    verts.push_back(g);
    verts.push_back(b);
    verts.push_back(a);
}

float smoothBand(float a, float b, float x);

struct DepthMap {
    std::vector<uint8_t> pixels;
    int w = 0, h = 0;
};

struct MeshData {
    std::vector<float> verts;
    std::vector<uint32_t> indices;
    float faceFront = 0.f;
    float faceX = 0.f, faceY = 0.53f;
    bool built = false;
};

// Builds the volume geometry for one character frame. Runs on the producer thread.
void buildMesh(const std::vector<uint8_t>& pixels, int w, int h, const DepthMap& dm, MeshData& out) {
    out.verts.clear();
    out.indices.clear();
    out.faceFront = 0.f;
    out.built = true;
    if (w < 8 || h < 8 || pixels.size() < static_cast<size_t>(w) * static_cast<size_t>(h) * 4) return;
    const int gw = 192;
    const int gh = 288;
    const size_t n = static_cast<size_t>(gw * gh);
    std::vector<uint8_t> core(n, 0);
    std::vector<uint8_t> rgba(n * 4, 0);
    int opaqueCells = 0;
    for (int gy = 0; gy < gh; ++gy) {
        for (int gx = 0; gx < gw; ++gx) {
            int x0 = gx * w / gw;
            int x1 = std::max(x0 + 1, (gx + 1) * w / gw);
            int y0 = gy * h / gh;
            int y1 = std::max(y0 + 1, (gy + 1) * h / gh);
            int bestA = 0, sr = 0, sg = 0, sb = 0, cnt = 0;
            int sx = std::max(1, (x1 - x0) / 3), sy = std::max(1, (y1 - y0) / 3);
            for (int y = y0; y < y1 && y < h; y += sy) {
                for (int x = x0; x < x1 && x < w; x += sx) {
                    const uint8_t* p = pixels.data() + (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4;
                    if (p[3] > bestA) bestA = p[3];
                    if (p[3] > 36) { sr += p[0]; sg += p[1]; sb += p[2]; cnt++; }
                }
            }
            size_t i = static_cast<size_t>(gy * gw + gx);
            if (cnt > 0) {
                rgba[i * 4] = static_cast<uint8_t>(sr / cnt);
                rgba[i * 4 + 1] = static_cast<uint8_t>(sg / cnt);
                rgba[i * 4 + 2] = static_cast<uint8_t>(sb / cnt);
                rgba[i * 4 + 3] = 255;
            }
            if (bestA > 36) { core[i] = 1; opaqueCells++; }
        }
    }
    if (opaqueCells < 20) return;
    // Pad the silhouette so the soft edge of the texture is never clipped.
    std::vector<uint8_t> solid = core;
    std::vector<uint8_t> padded = rgba;
    for (int gy = 0; gy < gh; ++gy) {
        const int pad = 2;
        for (int gx = 0; gx < gw; ++gx) {
            size_t i = static_cast<size_t>(gy * gw + gx);
            if (core[i]) continue;
            bool found = false;
            for (int oy = -pad; oy <= pad && !found; ++oy) {
                int yy = gy + oy;
                if (yy < 0 || yy >= gh) continue;
                for (int ox = -pad; ox <= pad; ++ox) {
                    int xx = gx + ox;
                    if (xx < 0 || xx >= gw) continue;
                    size_t j = static_cast<size_t>(yy * gw + xx);
                    if (!core[j]) continue;
                    solid[i] = 1;
                    std::memcpy(&padded[i * 4], &rgba[j * 4], 4);
                    found = true;
                    break;
                }
            }
        }
    }
    rgba.swap(padded);

    const float worldH = kBodyHeight;
    const float worldW = worldH * static_cast<float>(w) / static_cast<float>(h);
    const float cell = 0.5f * (worldW / gw + worldH / gh);

    std::vector<float> front(n, 0.f), back(n, 0.f), mid(n, 0.f);
    std::vector<uint8_t> known(n, 0);
    int knownCount = 0;
    if (dm.w > 0 && dm.h > 0 && dm.pixels.size() >= static_cast<size_t>(dm.w) * dm.h * 4) {
        for (int gy = 0; gy < gh; ++gy) {
            for (int gx = 0; gx < gw; ++gx) {
                size_t i = static_cast<size_t>(gy * gw + gx);
                if (!core[i]) continue;
                int x0 = static_cast<int>(std::floor(gx * static_cast<float>(dm.w) / gw));
                int x1 = std::max(x0 + 1, static_cast<int>(std::ceil((gx + 1) * static_cast<float>(dm.w) / gw)));
                int y0 = static_cast<int>(std::floor(gy * static_cast<float>(dm.h) / gh));
                int y1 = std::max(y0 + 1, static_cast<int>(std::ceil((gy + 1) * static_cast<float>(dm.h) / gh)));
                float f = 0, b = 0, m = 0; int c = 0;
                for (int y = y0; y < y1 && y < dm.h; ++y) {
                    for (int x = x0; x < x1 && x < dm.w; ++x) {
                        const uint8_t* p = dm.pixels.data() + (static_cast<size_t>(y) * dm.w + x) * 4;
                        if (p[3] < 200) continue;
                        f += p[0]; b += p[1]; m += p[2]; c++;
                    }
                }
                if (!c) continue;
                front[i] = f / c / 255.f * 0.2f;
                back[i] = b / c / 255.f * 0.2f;
                mid[i] = (m / c - 128.f) / 127.f * 0.2f;
                known[i] = 1;
                knownCount++;
            }
        }
    }
    if (knownCount < opaqueCells / 3) {
        // Fallback: inflate the silhouette.
        std::vector<float> dist(n, 0.f);
        for (size_t i = 0; i < n; ++i) dist[i] = core[i] ? 1e6f : 0.f;
        for (int gy = 0; gy < gh; ++gy) for (int gx = 0; gx < gw; ++gx) {
            size_t i = static_cast<size_t>(gy * gw + gx);
            if (!core[i]) continue;
            float d = dist[i];
            if (gx > 0) d = std::min(d, dist[i - 1] + 1.f);
            if (gy > 0) d = std::min(d, dist[i - gw] + 1.f);
            dist[i] = d;
        }
        for (int gy = gh - 1; gy >= 0; --gy) for (int gx = gw - 1; gx >= 0; --gx) {
            size_t i = static_cast<size_t>(gy * gw + gx);
            if (!core[i]) continue;
            float d = dist[i];
            if (gx + 1 < gw) d = std::min(d, dist[i + 1] + 1.f);
            if (gy + 1 < gh) d = std::min(d, dist[i + gw] + 1.f);
            dist[i] = d;
        }
        for (size_t i = 0; i < n; ++i) {
            if (!core[i]) continue;
            float r = dist[i] * cell;
            front[i] = 0.12f * (1.f - std::exp(-r / 0.06f));
            back[i] = front[i];
            mid[i] = 0.f;
            known[i] = 1;
        }
    }
    // Fill cells the depth map missed from their neighbours.
    for (int pass = 0; pass < 4; ++pass) {
        std::vector<uint8_t> next = known;
        for (int gy = 1; gy < gh - 1; ++gy) for (int gx = 1; gx < gw - 1; ++gx) {
            size_t i = static_cast<size_t>(gy * gw + gx);
            if (known[i] || !solid[i]) continue;
            float f = 0, b = 0, m = 0; int c = 0;
            const size_t nb[4] = {i - 1, i + 1, i - gw, i + gw};
            for (size_t j : nb) if (known[j]) { f += front[j]; b += back[j]; m += mid[j]; c++; }
            if (!c) continue;
            float k = core[i] ? 0.8f : 0.f;
            front[i] = f / c * k; back[i] = b / c * k; mid[i] = m / c;
            next[i] = 1;
        }
        known.swap(next);
    }

    // Figure-relative height: 0 at the feet, 1 at the top of the head.
    const float figBottom = 1.f - (0.51f + kBodyFill * 0.5f);
    auto figY = [&](float yn) { return (yn - figBottom) / kBodyFill; };
    for (int gy = 0; gy < gh; ++gy) {
        float fy = figY((gy + 0.5f) / gh);
        // Legs meet the hips at the same depth; arms meet the shoulders.
        float legW = 1.f - smoothBand(0.40f, 0.52f, fy);
        float armW = 1.f - smoothBand(0.58f, 0.70f, fy);
        for (int gx = 0; gx < gw; ++gx) {
            size_t i = static_cast<size_t>(gy * gw + gx);
            if (!solid[i]) continue;
            float xw = std::fabs((gx + 0.5f) / gw - 0.5f) / kBodyFill;
            bool arm = fy > 0.43f && (xw > 0.135f || (fy > 0.52f && xw > 0.09f));
            mid[i] *= arm ? armW : (fy < 0.55f ? legW : 0.f);
        }
    }
    auto blur = [&](std::vector<float>& v, int passes) {
        for (int p = 0; p < passes; ++p) {
            std::vector<float> o = v;
            for (int gy = 1; gy < gh - 1; ++gy) for (int gx = 1; gx < gw - 1; ++gx) {
                size_t i = static_cast<size_t>(gy * gw + gx);
                if (!solid[i]) continue;
                float s = v[i]; int c = 1;
                const size_t nb[4] = {i - 1, i + 1, i - gw, i + gw};
                for (size_t j : nb) if (solid[j]) { s += v[j]; c++; }
                o[i] = s / c;
            }
            v.swap(o);
        }
    };
    blur(mid, 4);
    blur(front, 1);
    blur(back, 2);

    {
        // Depth of the face around the lips of this same frame.
        int fx = static_cast<int>((out.faceX / worldW + 0.5f) * gw);
        int fyc = static_cast<int>((out.faceY / worldH + 0.5f) * gh);
        float faceDepth = 0.f; int faceCells = 0;
        for (int gy = std::max(0, fyc - 2); gy <= std::min(gh - 1, fyc + 5); ++gy) {
            for (int gx = std::max(0, fx - 4); gx <= std::min(gw - 1, fx + 4); ++gx) {
                size_t i = static_cast<size_t>(gy * gw + gx);
                if (!core[i]) continue;
                faceDepth = std::max(faceDepth, front[i] + mid[i]);
                faceCells++;
            }
        }
        if (faceCells > 4) out.faceFront = faceDepth;
    }

    auto corner = [&](const std::vector<float>& v, int cx, int cy, bool edgeZero) {
        float s = 0.f; int c = 0; bool edge = false;
        for (int oy = -1; oy <= 0; ++oy) for (int ox = -1; ox <= 0; ++ox) {
            int x = cx + ox, y = cy + oy;
            if (x < 0 || y < 0 || x >= gw || y >= gh) { edge = true; continue; }
            size_t j = static_cast<size_t>(y * gw + x);
            if (!solid[j]) { edge = true; continue; }
            s += v[j]; c++;
        }
        if (!c) return 0.f;
        if (edgeZero && edge) return 0.f;
        return s / c;
    };
    // Precompute corner heights so front and back share a closed rim.
    const int cw = gw + 1;
    std::vector<float> cf(static_cast<size_t>(cw * (gh + 1)), 0.f), cb(cf.size(), 0.f);
    for (int cy = 0; cy <= gh; ++cy) for (int cx = 0; cx <= gw; ++cx) {
        size_t k = static_cast<size_t>(cy * cw + cx);
        float m = corner(mid, cx, cy, false);
        cf[k] = m + corner(front, cx, cy, true);
        cb[k] = m - corner(back, cx, cy, true);
    }
    auto F = [&](int x, int y) { return cf[static_cast<size_t>(std::clamp(y, 0, gh) * cw + std::clamp(x, 0, gw))]; };
    auto B = [&](int x, int y) { return cb[static_cast<size_t>(std::clamp(y, 0, gh) * cw + std::clamp(x, 0, gw))]; };

    std::vector<float>& verts = out.verts;
    std::vector<uint32_t>& indices = out.indices;
    verts.reserve(static_cast<size_t>(opaqueCells) * 10 * 12);
    indices.reserve(static_cast<size_t>(opaqueCells) * 14);
    float maxDepth = 0.f;
    const float dx = worldW / gw, dy = worldH / gh;
    for (int gy = 0; gy < gh; ++gy) {
        float fy = figY((gy + 0.5f) / gh);
        for (int gx = 0; gx < gw; ++gx) {
            size_t i = static_cast<size_t>(gy * gw + gx);
            if (!solid[i]) continue;
            float r = rgba[i * 4] / 255.f, g = rgba[i * 4 + 1] / 255.f, b = rgba[i * 4 + 2] / 255.f;
            bool skin = r > 0.35f && r > g && g > b - 0.03f && r - b > 0.07f;
            // Back of the head is hair; the back of the shirt collar is cloth.
            float br = r * 0.55f, bg = g * 0.55f, bb = b * 0.55f;
            if (fy > 0.80f || (fy > 0.74f && skin)) { br = 0.09f; bg = 0.08f; bb = 0.08f; }
            const int ox[4] = {0, 1, 1, 0}, oy[4] = {0, 0, 1, 1};
            for (int side = 0; side < 2; ++side) {
                uint32_t base = static_cast<uint32_t>(verts.size() / 12);
                for (int k = 0; k < 4; ++k) {
                    int cx = gx + ox[k], cy = gy + oy[k];
                    float u = static_cast<float>(cx) / gw, v = static_cast<float>(cy) / gh;
                    float z = side == 0 ? F(cx, cy) : B(cx, cy);
                    float zx = side == 0 ? F(cx + 1, cy) - F(cx - 1, cy) : B(cx + 1, cy) - B(cx - 1, cy);
                    float zy = side == 0 ? F(cx, cy + 1) - F(cx, cy - 1) : B(cx, cy + 1) - B(cx, cy - 1);
                    float nx = -zx / (2 * dx), ny = -zy / (2 * dy), nz = 1.f;
                    if (side == 1) { nx = -nx; ny = -ny; nz = -1.f; }
                    float l = std::sqrt(nx * nx + ny * ny + nz * nz);
                    maxDepth = std::max(maxDepth, z);
                    if (side == 0) pushVert(verts, (u - 0.5f) * worldW, (v - 0.5f) * worldH, z, nx / l, ny / l, nz / l, u, v, r, g, b, 1.f);
                    else pushVert(verts, (u - 0.5f) * worldW, (v - 0.5f) * worldH, z, nx / l, ny / l, nz / l, u, v, br, bg, bb, 0.35f);
                }
                if (side == 0) indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
                else indices.insert(indices.end(), {base, base + 2, base + 1, base, base + 3, base + 2});
            }
        }
    }
    static bool loggedMesh = false;
    if (!loggedMesh) {
        loggedMesh = true;
        LOGI("volume mesh cells %d indices %d depth %.2f mapped %d", opaqueCells, static_cast<int>(indices.size()), maxDepth, knownCount);
    }
}

void uploadMesh(MeshData& m) {
    gMeshRest.swap(m.verts);
    gMeshIndices.swap(m.indices);
    gMeshIndexCount = static_cast<GLsizei>(gMeshIndices.size());
    if (m.faceFront > 0.f) gFaceFront = m.faceFront;
    gLipX = m.faceX;
    gLipY = m.faceY;
    gHaveLip = true;
    m.built = false;
    if (gMeshIndexCount <= 0) return;
    glBindVertexArray(gMeshVao);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gMeshIbo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(gMeshIndices.size() * sizeof(uint32_t)), gMeshIndices.data(), GL_DYNAMIC_DRAW);
    glBindVertexArray(0);
}

float smoothBand(float a, float b, float x) {
    float t = (x - a) / std::max(1e-4f, b - a);
    if (t < 0.f) t = 0.f;
    if (t > 1.f) t = 1.f;
    return t * t * (3.f - 2.f * t);
}

void animateMesh() {
    if (gMeshRest.empty() || gMeshIndexCount <= 0) return;
    static const auto started = std::chrono::steady_clock::now();
    float t = std::chrono::duration<float>(std::chrono::steady_clock::now() - started).count();
    float heat = gHeatAmount;
    float kiss = gKissAmount;
    float speak = gSpeakAmount;
    float rate = 1.05f + heat * 1.15f;
    float breath = std::sin(t * rate);
    float sway = std::sin(t * 0.62f);
    // Fixed figure bounds so the joints do not drift as the silhouette changes.
    float figH = kBodyHeight * kBodyFill;
    float figBottom = (1.f - (0.51f + kBodyFill * 0.5f) - 0.5f) * kBodyHeight;
    float minY = figBottom + figH * 0.015f;
    float span = figH * 0.965f;
    float neckY = minY + span * 0.83f;
    float hipY = minY + span * 0.50f;
    // Hold the head still while kissing so the lips stay where they were aligned.
    float free = 1.f - std::min(1.f, std::max(0.f, kiss));
    float headPitch = (std::sin(t * (speak > 0.5f ? 7.4f : 1.15f)) * (speak > 0.5f ? 0.028f : 0.010f) + breath * 0.012f) * free;
    float headYaw = sway * (0.045f + heat * 0.02f) * free;
    float lean = heat * 0.015f * free;
    static std::vector<float> posed;
    posed.assign(gMeshRest.begin(), gMeshRest.end());
    for (size_t i = 0; i + 11 < posed.size(); i += 12) {
        float x = posed[i];
        float y = posed[i + 1];
        float z = posed[i + 2];
        float yn = (y - minY) / span;
        float chest = smoothBand(0.60f, 0.70f, yn) * (1.f - smoothBand(0.78f, 0.84f, yn));
        float amp = 0.010f + heat * 0.010f;
        z += chest * breath * amp;
        y += chest * breath * amp * 0.45f;
        x += x * chest * breath * 0.035f;
        x += sway * 0.014f * yn * free;
        y += breath * 0.004f * free;
        x += std::sin(t * 16.f + y * 8.f) * heat * 0.0014f * free;
        float upper = smoothBand(hipY, hipY + span * 0.16f, y);
        float turn = std::sin(t * 0.41f) * 0.07f * (1.f - std::min(1.f, kiss)) * upper;
        if (turn != 0.f) {
            float ct = std::cos(turn), st = std::sin(turn);
            float x2 = x * ct + z * st;
            z = -x * st + z * ct;
            x = x2;
        }
        if (upper > 0.f && lean > 0.001f) {
            float ly = y - hipY;
            float cp = std::cos(lean * upper);
            float sp = std::sin(lean * upper);
            float y2 = hipY + ly * cp - z * sp;
            float z2 = ly * sp + z * cp;
            y = y2;
            z = z2;
        }
        if (kiss > 0.001f) {
            // Lean in: the face stays put while the body below it falls back.
            float below = 1.f - smoothBand(0.45f, 0.80f, yn);
            z -= 0.16f * kiss * below;
        }
        float head = smoothBand(neckY - span * 0.03f, neckY + span * 0.08f, y);
        if (head > 0.f) {
            float ly = y - neckY;
            float cp = std::cos(headPitch * head);
            float sp = std::sin(headPitch * head);
            float y2 = neckY + ly * cp - z * sp;
            float z2 = ly * sp + z * cp;
            float cy = std::cos(headYaw * head);
            float sy = std::sin(headYaw * head);
            float x2 = x * cy + z2 * sy;
            float z3 = -x * sy + z2 * cy;
            x = x2;
            y = y2;
            z = z3;
        }
        posed[i] = x;
        posed[i + 1] = y;
        posed[i + 2] = z;
    }
    glBindVertexArray(gMeshVao);
    glBindBuffer(GL_ARRAY_BUFFER, gMeshVbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(posed.size() * sizeof(float)), posed.data(), GL_DYNAMIC_DRAW);
    glBindVertexArray(0);
}

uint64_t frameHash(const std::vector<uint8_t>& pixels) {
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < pixels.size(); i += 32) {
        h ^= pixels[i];
        h *= 1099511628211ull;
    }
    h ^= static_cast<uint64_t>(pixels.size());
    return h;
}

struct FrameSlot {
    std::vector<uint8_t> pixels;
    int w = 0, h = 0;
    uint64_t hash = 0;
    bool fresh = false;
    DepthMap depth;
    MeshData mesh;
};

std::mutex gSlotLock;
FrameSlot gBodySlot, gUiSlot;
std::atomic<bool> gProducing{false};

// Fetches character and UI frames off the XR thread so head tracking stays smooth.
void producerMain() {
    bool attached = false;
    if (!envAttach(&attached)) return;
    FrameSlot body, ui;
    auto lastUi = std::chrono::steady_clock::now() - std::chrono::seconds(1);
    while (gRunning) {
        if (!gProducing) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            continue;
        }
        auto start = std::chrono::steady_clock::now();
        if (hostFrame(body.pixels, body.w, body.h) && body.w > 0 && body.h > 0) {
            body.hash = 1;
            if (!hostDepth(body.depth.pixels, body.depth.w, body.depth.h)) body.depth.w = body.depth.h = 0;
            // Geometry and lip position travel with the texture they were measured from.
            body.mesh.faceY = hostSigned(gFaceOffset, 0.53f);
            body.mesh.faceX = hostSigned(gFaceShift, 0.f);
            // Rebuilding every other frame keeps the character near 30 fps; lips still update every frame.
            static int meshTick = 0;
            if ((meshTick++ & 1) == 0) {
                auto m0 = std::chrono::steady_clock::now();
                buildMesh(body.pixels, body.w, body.h, body.depth, body.mesh);
                static int meshLogs = 0;
                if (++meshLogs == 15) {
                    LOGI("mesh build %lldms", static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - m0).count()));
                }
            } else {
                body.mesh.built = false;
            }
            std::lock_guard<std::mutex> lock(gSlotLock);
            std::swap(gBodySlot, body);
            gBodySlot.fresh = true;
        }
        if (start - lastUi > std::chrono::milliseconds(60)) {
            lastUi = start;
            if (hostUiFrame(ui.pixels, ui.w, ui.h) && ui.w > 0 && ui.h > 0) {
                std::lock_guard<std::mutex> lock(gSlotLock);
                std::swap(gUiSlot, ui);
                gUiSlot.fresh = true;
            }
        }
        auto spent = std::chrono::steady_clock::now() - start;
        auto budget = std::chrono::milliseconds(28);
        if (spent < budget) std::this_thread::sleep_for(budget - spent);
    }
    if (attached) gVm->DetachCurrentThread();
}

void uploadFrame() {
    gHeatAmount = hostUnit(gHeat, 0.f);
    gSpeakAmount = hostUnit(gSpeaking, 0.f);
    gProducerKiss = gKissAmount;
    gProducing = true;
    static FrameSlot body, ui;
    bool gotBody = false, gotUi = false;
    {
        std::lock_guard<std::mutex> lock(gSlotLock);
        if (gBodySlot.fresh) {
            std::swap(body, gBodySlot);
            gBodySlot.fresh = false;
            gotBody = true;
        }
        if (gUiSlot.fresh) {
            std::swap(ui, gUiSlot);
            gUiSlot.fresh = false;
            gotUi = true;
        }
    }
    if (body.w > 0 && body.h > 0) {
        if (gTexW == 0 || gotBody) {
            uploadTexture(gTex, gTexW, gTexH, body.pixels, body.w, body.h);
            gMeshHash = body.hash;
            if (!body.mesh.built && gMeshRest.empty()) buildMesh(body.pixels, body.w, body.h, body.depth, body.mesh);
            if (body.mesh.built) uploadMesh(body.mesh);
            else {
                gLipX = body.mesh.faceX;
                gLipY = body.mesh.faceY;
                gHaveLip = true;
            }
        }
        animateMesh();
    }
    if (ui.w > 0 && ui.h > 0 && (gUiW == 0 || gotUi)) {
        uploadTexture(gUiTex, gUiW, gUiH, ui.pixels, ui.w, ui.h);
    }
    static auto lastStatus = std::chrono::steady_clock::now();
    static int bodyFrames = 0, uiFrames = 0;
    if (gotBody) bodyFrames++;
    if (gotUi) uiFrames++;
    auto now = std::chrono::steady_clock::now();
    int every = gStatusLogs < 5 ? 2 : 30;
    if (now - lastStatus > std::chrono::seconds(every)) {
        lastStatus = now;
        gStatusLogs++;
        LOGI("frames body=%d ui=%d tex=%dx%d uitex=%dx%d mesh=%d gl=0x%x", bodyFrames, uiFrames,
                gTexW, gTexH, gUiW, gUiH, gMeshIndexCount, glGetError());
        bodyFrames = uiFrames = 0;
    }
}

void renderFrame(XrTime time) {
    XrFrameWaitInfo wi{XR_TYPE_FRAME_WAIT_INFO};
    XrFrameState fs{XR_TYPE_FRAME_STATE};
    if (!XR_SUCCEEDED(xrWaitFrame(gSession, &wi, &fs))) return;
    XrFrameBeginInfo bi{XR_TYPE_FRAME_BEGIN_INFO};
    if (!XR_SUCCEEDED(xrBeginFrame(gSession, &bi))) return;

    std::vector<XrCompositionLayerProjectionView> projViews(gViews.size());
    XrCompositionLayerProjection proj{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    XrCompositionLayerPassthroughFB pass{XR_TYPE_COMPOSITION_LAYER_PASSTHROUGH_FB};
    const XrCompositionLayerBaseHeader* layers[2];
    uint32_t layerCount = 0;

    if (fs.shouldRender) {
        XrViewLocateInfo vli{XR_TYPE_VIEW_LOCATE_INFO};
        vli.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        vli.displayTime = fs.predictedDisplayTime;
        vli.space = gLocal;
        XrViewState vs{XR_TYPE_VIEW_STATE};
        uint32_t viewCount = static_cast<uint32_t>(gViews.size());
        XrResult located = xrLocateViews(gSession, &vli, &vs, viewCount, &viewCount, gViews.data());
        static bool loggedViews = false;
        if (!loggedViews) {
            loggedViews = true;
            LOGI("locate views %d flags %llu count %u pose %.2f %.2f %.2f q %.2f %.2f %.2f %.2f",
                    located, static_cast<unsigned long long>(vs.viewStateFlags), viewCount,
                    gViews.empty() ? 0.f : gViews[0].pose.position.x,
                    gViews.empty() ? 0.f : gViews[0].pose.position.y,
                    gViews.empty() ? 0.f : gViews[0].pose.position.z,
                    gViews.empty() ? 0.f : gViews[0].pose.orientation.x,
                    gViews.empty() ? 0.f : gViews[0].pose.orientation.y,
                    gViews.empty() ? 0.f : gViews[0].pose.orientation.z,
                    gViews.empty() ? 0.f : gViews[0].pose.orientation.w);
        }

        XrPosef head{};
        head.orientation.w = 1.f;
        bool haveHead = locateHead(fs.predictedDisplayTime, head);
        if (!haveHead && viewCount > 0) {
            head = gViews[0].pose;
            haveHead = true;
        }
        if (gRecenterAt != 0 && fs.predictedDisplayTime >= gRecenterAt) {
            gRecenterAt = 0;
            gRecenter = true;
        }
        gKissAmount = hostKissClose();
        uploadFrame();
        if (haveHead) {
            bool tracked = (vs.viewStateFlags & XR_VIEW_STATE_POSITION_VALID_BIT)
                    && (vs.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT);
            updateAnchor(head, 1.f / 72.f, tracked);
            updatePointer(fs.predictedDisplayTime, head);
        }

        float model[16], uiModel[16], view[16], projM[16], mv[16], mvp[16], uiMvp[16];
        meshModelMatrix(model, gBodyYaw, gAnchor);
        float uiAspect = gUiH > 0 ? static_cast<float>(gUiW) / static_cast<float>(gUiH) : 960.f / 1440.f;
        modelMatrix(uiModel, gAnchorYaw, uiHeight(), uiAspect, uiAnchor());
        float lightWorld[3] = {0.28f, 0.72f, 0.55f};

        for (uint32_t i = 0; i < viewCount; ++i) {
            Swapchain& sc = gSwapchains[i];
            XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
            uint32_t index = 0;
            xrAcquireSwapchainImage(sc.handle, &ai, &index);
            XrSwapchainImageWaitInfo sw{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
            sw.timeout = XR_INFINITE_DURATION;
            xrWaitSwapchainImage(sc.handle, &sw);

            glBindFramebuffer(GL_FRAMEBUFFER, sc.fbos[index]);
            glViewport(0, 0, sc.width, sc.height);
            glClearColor(0.f, 0.f, 0.f, 0.f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glEnable(GL_DEPTH_TEST);
            glDepthFunc(GL_LEQUAL);
            glDepthMask(GL_TRUE);

            viewMatrix(gViews[i].pose, view);
            projMatrix(gViews[i].fov, 0.02f, 40.f, projM);
            matMul(mv, view, model);
            matMul(mvp, projM, mv);

            glActiveTexture(GL_TEXTURE0);
            if (gMeshIndexCount > 0 && gTexW > 0) {
                glUseProgram(gMeshProgram);
                glUniformMatrix4fv(gMeshMvpLoc, 1, GL_FALSE, mvp);
                glUniformMatrix4fv(gMeshModelLoc, 1, GL_FALSE, model);
                GLint lightLoc = glGetUniformLocation(gMeshProgram, "uLight");
                if (lightLoc >= 0) glUniform3fv(lightLoc, 1, lightWorld);
                GLint sampler = glGetUniformLocation(gMeshProgram, "uTex");
                if (sampler >= 0) glUniform1i(sampler, 0);
                glBindTexture(GL_TEXTURE_2D, gTex);
                glBindVertexArray(gMeshVao);
                glDrawElements(GL_TRIANGLES, gMeshIndexCount, GL_UNSIGNED_INT, nullptr);
            }
            if (gMeshIndexCount <= 0 && gTexW > 0 && gTexH > 0) {
                float front[16], frontMv[16], frontMvp[16];
                float aspect = static_cast<float>(gTexW) / static_cast<float>(gTexH);
                modelMatrix(front, gAnchorYaw, kBodyHeight, aspect, gAnchor);
                matMul(frontMv, view, front);
                matMul(frontMvp, projM, frontMv);
                glEnable(GL_DEPTH_TEST);
                glDepthMask(GL_TRUE);
                glUseProgram(gProgram);
                glUniformMatrix4fv(gMvpLoc, 1, GL_FALSE, frontMvp);
                GLint sampler = glGetUniformLocation(gProgram, "uTex");
                if (sampler >= 0) glUniform1i(sampler, 0);
                glBindTexture(GL_TEXTURE_2D, gTex);
                glBindVertexArray(gVao);
                glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            }

            if (gUiW > 0 && gUiH > 0) {
                matMul(mv, view, uiModel);
                matMul(uiMvp, projM, mv);
                glDisable(GL_DEPTH_TEST);
                glDepthMask(GL_FALSE);
                glUseProgram(gProgram);
                glUniformMatrix4fv(gMvpLoc, 1, GL_FALSE, uiMvp);
                GLint sampler = glGetUniformLocation(gProgram, "uTex");
                if (sampler >= 0) glUniform1i(sampler, 0);
                glBindTexture(GL_TEXTURE_2D, gUiTex);
                glBindVertexArray(gVao);
                glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                glDepthMask(GL_TRUE);
                glEnable(GL_DEPTH_TEST);
            }

            {
                XrVector3f a = gAimPose.position;
                XrVector3f b = gRayEnd;
                XrVector3f d{b.x - a.x, b.y - a.y, b.z - a.z};
                XrVector3f side{-d.z, 0.f, d.x};
                float sl = std::sqrt(side.x * side.x + side.z * side.z);
                if (sl < 1e-4f) side = {0.01f, 0.f, 0.f};
                else {
                    side.x = side.x / sl * 0.004f;
                    side.z = side.z / sl * 0.004f;
                }
                float line[6 * 3] = {
                        a.x - side.x, a.y, a.z - side.z,
                        a.x + side.x, a.y, a.z + side.z,
                        b.x + side.x, b.y, b.z + side.z,
                        a.x - side.x, a.y, a.z - side.z,
                        b.x + side.x, b.y, b.z + side.z,
                        b.x - side.x, b.y, b.z - side.z};
                float ident[16], lineMv[16], lineMvp[16];
                matIdentity(ident);
                matMul(lineMv, view, ident);
                matMul(lineMvp, projM, lineMv);
                glDisable(GL_DEPTH_TEST);
                glUseProgram(gSolidProgram);
                glUniformMatrix4fv(gSolidMvpLoc, 1, GL_FALSE, lineMvp);
                GLuint lineVbo = 0, lineVao = 0;
                glGenVertexArrays(1, &lineVao);
                glGenBuffers(1, &lineVbo);
                glBindVertexArray(lineVao);
                glBindBuffer(GL_ARRAY_BUFFER, lineVbo);
                glBufferData(GL_ARRAY_BUFFER, sizeof(line), line, GL_STREAM_DRAW);
                glEnableVertexAttribArray(0);
                glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, nullptr);
                glDrawArrays(GL_TRIANGLES, 0, 6);
                glBindVertexArray(0);
                glDeleteBuffers(1, &lineVbo);
                glDeleteVertexArrays(1, &lineVao);
                if (gRayHit) {
                    float cursor[16], cursorMv[16], cursorMvp[16];
                    modelMatrix(cursor, gAnchorYaw, 0.035f, 1.f, gRayEnd);
                    matMul(cursorMv, view, cursor);
                    matMul(cursorMvp, projM, cursorMv);
                    glUniformMatrix4fv(gSolidMvpLoc, 1, GL_FALSE, cursorMvp);
                    glBindVertexArray(gVao);
                    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                }
                glEnable(GL_DEPTH_TEST);
            }

            glBindVertexArray(0);
            glFlush();
            glBindFramebuffer(GL_FRAMEBUFFER, 0);

            XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
            xrReleaseSwapchainImage(sc.handle, &ri);

            projViews[i] = {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
            projViews[i].pose = gViews[i].pose;
            projViews[i].fov = gViews[i].fov;
            projViews[i].subImage.swapchain = sc.handle;
            projViews[i].subImage.imageRect.extent = {sc.width, sc.height};
        }
        proj.space = gLocal;
        proj.viewCount = viewCount;
        proj.views = projViews.data();
        proj.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT
                | XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT;
        if (gPassthroughOn) {
            pass.layerHandle = gPassLayer;
            pass.flags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
            pass.space = XR_NULL_HANDLE;
            layers[layerCount++] = reinterpret_cast<XrCompositionLayerBaseHeader*>(&pass);
        }
        layers[layerCount++] = reinterpret_cast<XrCompositionLayerBaseHeader*>(&proj);
    }

    XrFrameEndInfo ei{XR_TYPE_FRAME_END_INFO};
    ei.displayTime = fs.predictedDisplayTime;
    // Quest passthrough is an underlay. The frame blend mode stays opaque.
    ei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    ei.layerCount = fs.shouldRender ? layerCount : 0;
    ei.layers = fs.shouldRender ? layers : nullptr;
    XrResult end = xrEndFrame(gSession, &ei);
    if (XR_FAILED(end) && gPassthroughOn) {
        gPassthroughOn = false;
        LOGI("passthrough dropped after endFrame %d", end);
    }
    if (end == XR_ERROR_SESSION_LOST || end == XR_ERROR_INSTANCE_LOST) {
        gRestart = true;
        gRunning = false;
    }
    static int endLogs = 0;
    if (endLogs < 3 || XR_FAILED(end)) {
        endLogs++;
        LOGI("endFrame %d layers %u render %d pass %d", end, ei.layerCount, fs.shouldRender ? 1 : 0, gPassthroughOn ? 1 : 0);
    }
}

void destroyXr() {
    if (gPassLayer && xrDestroyPassthroughLayerFB_) xrDestroyPassthroughLayerFB_(gPassLayer);
    if (gPassthrough && xrDestroyPassthroughFB_) xrDestroyPassthroughFB_(gPassthrough);
    gPassLayer = XR_NULL_HANDLE;
    gPassthrough = XR_NULL_HANDLE;
    gPassthroughOn = false;
    for (auto& sc : gSwapchains) {
        if (!sc.fbos.empty()) glDeleteFramebuffers(static_cast<GLsizei>(sc.fbos.size()), sc.fbos.data());
        if (!sc.depths.empty()) glDeleteRenderbuffers(static_cast<GLsizei>(sc.depths.size()), sc.depths.data());
        if (sc.handle) xrDestroySwapchain(sc.handle);
    }
    gSwapchains.clear();
    if (gAim) xrDestroySpace(gAim);
    if (gAimLeft) xrDestroySpace(gAimLeft);
    if (gView) xrDestroySpace(gView);
    if (gLocal) xrDestroySpace(gLocal);
    if (gAimAction) xrDestroyAction(gAimAction);
    if (gAimLeftAction) xrDestroyAction(gAimLeftAction);
    if (gSelectAction) xrDestroyAction(gSelectAction);
    if (gSelectLeftAction) xrDestroyAction(gSelectLeftAction);
    if (gActions) xrDestroyActionSet(gActions);
    if (gSession) xrDestroySession(gSession);
    if (gInstance) xrDestroyInstance(gInstance);
    gAim = gAimLeft = gView = gLocal = XR_NULL_HANDLE;
    gAimAction = gAimLeftAction = gSelectAction = gSelectLeftAction = XR_NULL_HANDLE;
    gActions = XR_NULL_HANDLE;
    gSession = XR_NULL_HANDLE;
    gInstance = XR_NULL_HANDLE;
    gSessionRunning = false;
    gRecenter = false;
    gRecenterAt = 0;
    gPlaced = false;
    gPlacedWithTracking = false;
    gTex = gUiTex = 0;
    gTexW = gTexH = gUiW = gUiH = 0;
    gMeshHash = 0;
    gMeshRest.clear();
    gMeshIndices.clear();
    gMeshIndexCount = 0;
}

void threadMain() {
    bool attached = false;
    JNIEnv* env = envAttach(&attached);
    if (!env) {
        gRunning = false;
        failHost("jni attach failed");
        return;
    }
    if (!initEgl()) {
        gRunning = false;
        failHost("egl failed");
        if (attached) gVm->DetachCurrentThread();
        return;
    }
    if (!createInstance(env) || !createSession() || !createActions()) {
        gRunning = false;
        failHost("openxr session failed");
        destroyXr();
        destroyEgl();
        if (attached) gVm->DetachCurrentThread();
        return;
    }
    LOGI("openxr session created");
    gProducing = false;
    std::thread producer(producerMain);
    while (gRunning) {
        pollEvents();
        if (gSessionRunning) renderFrame(0);
        else {
            gProducing = false;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }
    producer.join();
    gProducing = false;
    if (gSessionRunning) {
        xrEndSession(gSession);
        gSessionRunning = false;
    }
    destroyXr();
    destroyEgl();
    gRunning = false;
    if (gRestart) failHost("restart");
    else if (gExiting) failHost("exit");
    gRestart = false;
    gExiting = false;
    if (attached) gVm->DetachCurrentThread();
}

}  // namespace

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*) {
    gVm = vm;
    return JNI_VERSION_1_6;
}

extern "C" JNIEXPORT jboolean JNICALL Java_jp_codex_lokikissquest_XrBridge_start(JNIEnv* env, jclass, jobject activity, jobject host) {
    if (gRunning) return JNI_TRUE;
    if (!activity || !host) return JNI_FALSE;
    if (gThread.joinable()) gThread.join();
    jclass hostClass = env->GetObjectClass(host);
    gRender = env->GetMethodID(hostClass, "renderXrFrame", "(II)Landroid/graphics/Bitmap;");
    gRenderUi = env->GetMethodID(hostClass, "renderXrUi", "(II)Landroid/graphics/Bitmap;");
    gRenderDepth = env->GetMethodID(hostClass, "renderXrDepth", "()Landroid/graphics/Bitmap;");
    if (!gRenderDepth) env->ExceptionClear();
    gPointer = env->GetMethodID(hostClass, "onXrPointer", "(FFI)V");
    gDistance = env->GetMethodID(hostClass, "xrDistance", "()F");
    gKissClose = env->GetMethodID(hostClass, "xrKissClose", "()F");
    gHeat = env->GetMethodID(hostClass, "xrHeat", "()F");
    gSpeaking = env->GetMethodID(hostClass, "xrSpeaking", "()F");
    gFaceOffset = env->GetMethodID(hostClass, "xrFaceOffset", "()F");
    gFaceShift = env->GetMethodID(hostClass, "xrFaceShift", "()F");
    gReady = env->GetMethodID(hostClass, "onXrReady", "()V");
    gFailed = env->GetMethodID(hostClass, "onXrFailed", "(Ljava/lang/String;)V");
    if (!gRender || !gRenderUi || !gPointer || !gDistance || !gKissClose || !gHeat || !gSpeaking || !gFaceOffset || !gFaceShift || !gReady || !gFailed) {
        LOGE("host methods missing");
        return JNI_FALSE;
    }
    if (gActivity) env->DeleteGlobalRef(gActivity);
    if (gHost) env->DeleteGlobalRef(gHost);
    gActivity = env->NewGlobalRef(activity);
    gHost = env->NewGlobalRef(host);
    gRunning = true;
    gThread = std::thread(threadMain);
    return JNI_TRUE;
}

extern "C" JNIEXPORT void JNICALL Java_jp_codex_lokikissquest_XrBridge_stop(JNIEnv*, jclass) {
    gRunning = false;
    if (gThread.joinable()) gThread.join();
}
