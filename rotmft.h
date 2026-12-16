/* rotmft.h - software video rotation as an MFPlay effect: a minimal IMFTransform in plain C.
 * Accepts RGB32 frames, outputs rotated RGB32 frames (90/270 swap width and height).
 * The topology loader inserts the NV12 -> RGB32 converter in front of it automatically. */
#include <mftransform.h>
#include <mferror.h>
#include "rotmath.h"

static volatile LONG g_rotOutW, g_rotOutH;      /* size of the rotated frames (for Fill / Fit math) */

static const GUID G_IMFTRANSFORM_IID = {0xbf94c121,0x5b05,0x4e6f,{0x80,0x00,0xba,0x59,0x89,0x61,0x41,0x4d}};

typedef struct {
    IMFTransformVtbl *lpVtbl;
    LONG ref;
    int deg;                                   /* 90, 180, 270 */
    IMFMediaType *inType, *outType;
    IMFSample *pending;
    UINT32 w, h;                               /* input frame size */
    int stride, bottomUp;                      /* input layout */
} RotMft;

#define RM(t) ((RotMft *)(t))

static void RM_Dims(RotMft *m, UINT32 *ow, UINT32 *oh) {
    if (m->deg == 180) { *ow = m->w; *oh = m->h; } else { *ow = m->h; *oh = m->w; }
}
static BOOL RM_IsRgb32(IMFMediaType *t, UINT32 *w, UINT32 *h) {
    GUID major, sub; UINT64 sz = 0;
    if (FAILED(IMFMediaType_GetGUID(t, &MF_MT_MAJOR_TYPE, &major)) || !IsEqualGUID(&major, &MFMediaType_Video)) return FALSE;
    if (FAILED(IMFMediaType_GetGUID(t, &MF_MT_SUBTYPE, &sub)) || !IsEqualGUID(&sub, &MFVideoFormat_RGB32)) return FALSE;
    if (FAILED(IMFMediaType_GetUINT64(t, &MF_MT_FRAME_SIZE, &sz))) return FALSE;
    *w = (UINT32)(sz >> 32); *h = (UINT32)(sz & 0xffffffffu);
    return *w > 0 && *h > 0 && *w < 16384 && *h < 16384;
}

static ULONG STDMETHODCALLTYPE RM_AddRef(IMFTransform *t) { return (ULONG)InterlockedIncrement(&RM(t)->ref); }
static HRESULT STDMETHODCALLTYPE RM_QI(IMFTransform *t, REFIID r, void **o) {
    if (IsEqualIID(r, &IID_IUnknown) || IsEqualIID(r, &G_IMFTRANSFORM_IID)) { *o = t; RM_AddRef(t); return S_OK; }
    *o = NULL; return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE RM_Release(IMFTransform *t) {
    RotMft *m = RM(t);
    LONG n = InterlockedDecrement(&m->ref);
    if (n == 0) {
        if (m->inType)  IMFMediaType_Release(m->inType);
        if (m->outType) IMFMediaType_Release(m->outType);
        if (m->pending) IMFSample_Release(m->pending);
        HeapFree(GetProcessHeap(), 0, m);
    }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE RM_GetStreamLimits(IMFTransform *t, DWORD *a, DWORD *b, DWORD *c, DWORD *d) {
    (void)t; *a = *b = *c = *d = 1; return S_OK;
}
static HRESULT STDMETHODCALLTYPE RM_GetStreamCount(IMFTransform *t, DWORD *i, DWORD *o) { (void)t; *i = *o = 1; return S_OK; }
static HRESULT STDMETHODCALLTYPE RM_GetStreamIDs(IMFTransform *t, DWORD a, DWORD *b, DWORD c, DWORD *d) {
    (void)t; (void)a; (void)b; (void)c; (void)d; return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE RM_GetInputStreamInfo(IMFTransform *t, DWORD id, MFT_INPUT_STREAM_INFO *si) {
    RotMft *m = RM(t); (void)id;
    ZeroMemory(si, sizeof *si);
    si->dwFlags = MFT_INPUT_STREAM_WHOLE_SAMPLES | MFT_INPUT_STREAM_SINGLE_SAMPLE_PER_BUFFER | MFT_INPUT_STREAM_FIXED_SAMPLE_SIZE;
    si->cbSize = m->inType ? m->w * m->h * 4 : 0;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE RM_GetOutputStreamInfo(IMFTransform *t, DWORD id, MFT_OUTPUT_STREAM_INFO *si) {
    RotMft *m = RM(t); (void)id;
    ZeroMemory(si, sizeof *si);
    si->dwFlags = MFT_OUTPUT_STREAM_WHOLE_SAMPLES | MFT_OUTPUT_STREAM_SINGLE_SAMPLE_PER_BUFFER | MFT_OUTPUT_STREAM_FIXED_SAMPLE_SIZE;
    si->cbSize = m->inType ? m->w * m->h * 4 : 0;       /* same number of pixels in and out */
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE RM_GetAttributes(IMFTransform *t, IMFAttributes **a) { (void)t; (void)a; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE RM_GetStreamAttributes(IMFTransform *t, DWORD id, IMFAttributes **a) { (void)t; (void)id; (void)a; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE RM_DeleteInputStream(IMFTransform *t, DWORD id) { (void)t; (void)id; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE RM_AddInputStreams(IMFTransform *t, DWORD n, DWORD *ids) { (void)t; (void)n; (void)ids; return E_NOTIMPL; }

static HRESULT STDMETHODCALLTYPE RM_GetInputAvailableType(IMFTransform *t, DWORD id, DWORD idx, IMFMediaType **pp) {
    (void)t; (void)id;
    if (idx > 0) return MF_E_NO_MORE_TYPES;
    IMFMediaType *mt = NULL;
    HRESULT hr = MFCreateMediaType(&mt);
    if (FAILED(hr)) return hr;
    IMFMediaType_SetGUID(mt, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
    IMFMediaType_SetGUID(mt, &MF_MT_SUBTYPE, &MFVideoFormat_RGB32);
    *pp = mt;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE RM_GetOutputAvailableType(IMFTransform *t, DWORD id, DWORD idx, IMFMediaType **pp) {
    RotMft *m = RM(t); (void)id;
    if (idx > 0) return MF_E_NO_MORE_TYPES;
    if (!m->inType) return MF_E_TRANSFORM_TYPE_NOT_SET;
    UINT32 ow, oh;
    RM_Dims(m, &ow, &oh);
    IMFMediaType *mt = NULL;
    HRESULT hr = MFCreateMediaType(&mt);
    if (FAILED(hr)) return hr;
    IMFMediaType_CopyAllItems(m->inType, (IMFAttributes *)mt);            /* frame rate, aspect ratio, ... */
    IMFMediaType_SetGUID(mt, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
    IMFMediaType_SetGUID(mt, &MF_MT_SUBTYPE, &MFVideoFormat_RGB32);
    IMFMediaType_SetUINT64(mt, &MF_MT_FRAME_SIZE, ((UINT64)ow << 32) | oh);
    IMFMediaType_SetUINT32(mt, &MF_MT_DEFAULT_STRIDE, ow * 4);            /* positive = top-down */
    IMFMediaType_SetUINT32(mt, &MF_MT_SAMPLE_SIZE, ow * oh * 4);
    IMFMediaType_SetUINT32(mt, &MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    IMFMediaType_SetUINT32(mt, &MF_MT_ALL_SAMPLES_INDEPENDENT, 1);
    IMFMediaType_SetUINT32(mt, &MF_MT_FIXED_SIZE_SAMPLES, 1);
    *pp = mt;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE RM_SetInputType(IMFTransform *t, DWORD id, IMFMediaType *type, DWORD flags) {
    RotMft *m = RM(t); (void)id;
    if (m->pending) return MF_E_TRANSFORM_CANNOT_CHANGE_MEDIATYPE_WHILE_PROCESSING;
    if (!type) {
        if (m->inType)  { IMFMediaType_Release(m->inType);  m->inType = NULL; }
        if (m->outType) { IMFMediaType_Release(m->outType); m->outType = NULL; }
        return S_OK;
    }
    UINT32 w, h;
    if (!RM_IsRgb32(type, &w, &h)) return MF_E_INVALIDMEDIATYPE;
    if (flags & MFT_SET_TYPE_TEST_ONLY) return S_OK;
    if (m->inType)  IMFMediaType_Release(m->inType);
    if (m->outType) { IMFMediaType_Release(m->outType); m->outType = NULL; }
    IMFMediaType_AddRef(type);
    m->inType = type; m->w = w; m->h = h;
    UINT32 s = 0;
    if (SUCCEEDED(IMFMediaType_GetUINT32(type, &MF_MT_DEFAULT_STRIDE, &s)) && (int)s != 0) {
        m->bottomUp = (int)s < 0;
        m->stride = (int)s < 0 ? -(int)s : (int)s;
    } else { m->bottomUp = 1; m->stride = (int)w * 4; }                     /* RGB default: bottom-up */
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE RM_SetOutputType(IMFTransform *t, DWORD id, IMFMediaType *type, DWORD flags) {
    RotMft *m = RM(t); (void)id;
    if (m->pending) return MF_E_TRANSFORM_CANNOT_CHANGE_MEDIATYPE_WHILE_PROCESSING;
    if (!type) { if (m->outType) { IMFMediaType_Release(m->outType); m->outType = NULL; } return S_OK; }
    if (!m->inType) return MF_E_TRANSFORM_TYPE_NOT_SET;
    UINT32 w, h, ow, oh;
    if (!RM_IsRgb32(type, &w, &h)) return MF_E_INVALIDMEDIATYPE;
    RM_Dims(m, &ow, &oh);
    if (w != ow || h != oh) return MF_E_INVALIDMEDIATYPE;
    if (flags & MFT_SET_TYPE_TEST_ONLY) return S_OK;
    if (m->outType) IMFMediaType_Release(m->outType);
    IMFMediaType_AddRef(type);
    m->outType = type;
    g_rotOutW = (LONG)ow; g_rotOutH = (LONG)oh;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE RM_GetInputCurrentType(IMFTransform *t, DWORD id, IMFMediaType **pp) {
    RotMft *m = RM(t); (void)id;
    if (!m->inType) return MF_E_TRANSFORM_TYPE_NOT_SET;
    IMFMediaType_AddRef(m->inType); *pp = m->inType; return S_OK;
}
static HRESULT STDMETHODCALLTYPE RM_GetOutputCurrentType(IMFTransform *t, DWORD id, IMFMediaType **pp) {
    RotMft *m = RM(t); (void)id;
    if (!m->outType) return MF_E_TRANSFORM_TYPE_NOT_SET;
    IMFMediaType_AddRef(m->outType); *pp = m->outType; return S_OK;
}
static HRESULT STDMETHODCALLTYPE RM_GetInputStatus(IMFTransform *t, DWORD id, DWORD *flags) {
    (void)id; *flags = RM(t)->pending ? 0 : MFT_INPUT_STATUS_ACCEPT_DATA; return S_OK;
}
static HRESULT STDMETHODCALLTYPE RM_GetOutputStatus(IMFTransform *t, DWORD *flags) {
    *flags = RM(t)->pending ? MFT_OUTPUT_STATUS_SAMPLE_READY : 0; return S_OK;
}
static HRESULT STDMETHODCALLTYPE RM_SetOutputBounds(IMFTransform *t, LONGLONG lo, LONGLONG hi) { (void)t; (void)lo; (void)hi; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE RM_ProcessEvent(IMFTransform *t, DWORD id, IMFMediaEvent *e) { (void)t; (void)id; (void)e; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE RM_ProcessMessage(IMFTransform *t, MFT_MESSAGE_TYPE msg, ULONG_PTR param) {
    RotMft *m = RM(t); (void)param;
    if (msg == MFT_MESSAGE_COMMAND_FLUSH) { if (m->pending) { IMFSample_Release(m->pending); m->pending = NULL; } return S_OK; }
    if (msg == MFT_MESSAGE_SET_D3D_MANAGER) return E_NOTIMPL;           /* software only */
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE RM_ProcessInput(IMFTransform *t, DWORD id, IMFSample *s, DWORD flags) {
    RotMft *m = RM(t); (void)id; (void)flags;
    if (!m->inType || !m->outType) return MF_E_TRANSFORM_TYPE_NOT_SET;
    if (!s) return E_POINTER;
    if (m->pending) return MF_E_NOTACCEPTING;
    IMFSample_AddRef(s);
    m->pending = s;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE RM_ProcessOutput(IMFTransform *t, DWORD flags, DWORD n, MFT_OUTPUT_DATA_BUFFER *buf, DWORD *status) {
    RotMft *m = RM(t); (void)flags;
    if (n != 1 || !buf) return E_INVALIDARG;
    if (!m->inType || !m->outType) return MF_E_TRANSFORM_TYPE_NOT_SET;
    if (!m->pending) return MF_E_TRANSFORM_NEED_MORE_INPUT;
    IMFSample *out = buf->pSample;
    if (!out) return E_INVALIDARG;

    UINT32 ow, oh;
    RM_Dims(m, &ow, &oh);
    DWORD outBytes = ow * oh * 4;
    IMFMediaBuffer *ib = NULL, *ob = NULL;
    HRESULT hr = IMFSample_ConvertToContiguousBuffer(m->pending, &ib);
    if (SUCCEEDED(hr)) hr = IMFSample_ConvertToContiguousBuffer(out, &ob);
    if (SUCCEEDED(hr)) {
        BYTE *sp = NULL, *dp = NULL; DWORD smax = 0, scur = 0, dmax = 0, dcur = 0;
        if (SUCCEEDED(IMFMediaBuffer_Lock(ib, &sp, &smax, &scur))) {
            if (SUCCEEDED(IMFMediaBuffer_Lock(ob, &dp, &dmax, &dcur))) {
                if (dmax >= outBytes) {
                    size_t need = (size_t)m->stride * (m->h - 1) + (size_t)m->w * 4;
                    if (scur >= need) RotateImage(sp, (int)m->w, (int)m->h, m->stride, m->bottomUp, dp, m->deg);
                    else ZeroMemory(dp, outBytes);                       /* short buffer: black frame */
                    IMFMediaBuffer_SetCurrentLength(ob, outBytes);
                } else hr = MF_E_BUFFERTOOSMALL;
                IMFMediaBuffer_Unlock(ob);
            } else hr = E_FAIL;
            IMFMediaBuffer_Unlock(ib);
        } else hr = E_FAIL;
    }
    if (ib) IMFMediaBuffer_Release(ib);
    if (ob) IMFMediaBuffer_Release(ob);
    if (FAILED(hr)) return hr;

    IMFSample_CopyAllItems(m->pending, (IMFAttributes *)out);             /* clean point, discontinuity, ... */
    LONGLONG tm = 0, dur = 0;
    if (SUCCEEDED(IMFSample_GetSampleTime(m->pending, &tm)))     IMFSample_SetSampleTime(out, tm);
    if (SUCCEEDED(IMFSample_GetSampleDuration(m->pending, &dur))) IMFSample_SetSampleDuration(out, dur);
    IMFSample_Release(m->pending);
    m->pending = NULL;
    buf->dwStatus = 0; buf->pEvents = NULL;
    if (status) *status = 0;
    return S_OK;
}

static IMFTransformVtbl rotVtbl = {
    .QueryInterface = RM_QI, .AddRef = RM_AddRef, .Release = RM_Release,
    .GetStreamLimits = RM_GetStreamLimits, .GetStreamCount = RM_GetStreamCount, .GetStreamIDs = RM_GetStreamIDs,
    .GetInputStreamInfo = RM_GetInputStreamInfo, .GetOutputStreamInfo = RM_GetOutputStreamInfo,
    .GetAttributes = RM_GetAttributes,
    .GetInputStreamAttributes = RM_GetStreamAttributes, .GetOutputStreamAttributes = RM_GetStreamAttributes,
    .DeleteInputStream = RM_DeleteInputStream, .AddInputStreams = RM_AddInputStreams,
    .GetInputAvailableType = RM_GetInputAvailableType, .GetOutputAvailableType = RM_GetOutputAvailableType,
    .SetInputType = RM_SetInputType, .SetOutputType = RM_SetOutputType,
    .GetInputCurrentType = RM_GetInputCurrentType, .GetOutputCurrentType = RM_GetOutputCurrentType,
    .GetInputStatus = RM_GetInputStatus, .GetOutputStatus = RM_GetOutputStatus,
    .SetOutputBounds = RM_SetOutputBounds, .ProcessEvent = RM_ProcessEvent,
    .ProcessMessage = RM_ProcessMessage, .ProcessInput = RM_ProcessInput, .ProcessOutput = RM_ProcessOutput
};

static IMFTransform *RotMftCreate(int deg) {
    RotMft *m = (RotMft *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *m);
    if (!m) return NULL;
    m->lpVtbl = &rotVtbl; m->ref = 1; m->deg = deg;
    g_rotOutW = g_rotOutH = 0;
    return (IMFTransform *)m;
}
