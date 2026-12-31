/* What the game links to but does without on Linux: the editor's windows, the fonts' maker (the finished fonts are in the FONTS folder), DirectShow, the
   drive for music CDs and so on. */
#define NOTHING(name) long long name() { return 0; }
#define FAILS(name) int name() { return -1; }
#define IDENTIFIER(name) const char name[16] = {0};

NOTHING(AppendMenuA) NOTHING(BeginPaint) NOTHING(ClientToScreen) NOTHING(CoTaskMemFree) NOTHING(CoUninitialize) NOTHING(CopyRect)
NOTHING(CreateFontIndirectA) NOTHING(CreateFontW) NOTHING(CreateMenu) NOTHING(CreateMutexA) NOTHING(CreatePopupMenu) NOTHING(DeleteObject)
NOTHING(DialogBoxParamA) NOTHING(DirectSoundEnumerateA) NOTHING(EndPaint) NOTHING(FormatMessageA) NOTHING(FreeLibrary) NOTHING(GetCharABCWidthsA)
NOTHING(GetCharABCWidthsW) NOTHING(GetClassNameA) NOTHING(GetCurrentThread) NOTHING(GetDC) NOTHING(GetDriveTypeA) NOTHING(GetGlyphOutlineW)
NOTHING(GetKerningPairsA) NOTHING(GetLastError) NOTHING(GetMenu) NOTHING(GetOpenFileNameA) NOTHING(GetSaveFileNameA) NOTHING(GetScrollInfo)
NOTHING(GetStockObject) NOTHING(GetTextFaceW) NOTHING(GetTextMetricsA) NOTHING(GetWindowPlacement) NOTHING(IsBadHugeWritePtr) NOTHING(IsBadReadPtr)
NOTHING(LoadCursorA) NOTHING(LoadIconA) NOTHING(OpenMutexA) NOTHING(RegCloseKey) NOTHING(RegFlushKey) NOTHING(RegisterClassExA) NOTHING(ReleaseDC)
NOTHING(SelectObject) NOTHING(SendDlgItemMessageA) NOTHING(SetActiveWindow) NOTHING(SetCursor) NOTHING(SetForegroundWindow) NOTHING(SetMenu)
NOTHING(SetScrollInfo) NOTHING(SetScrollRange) NOTHING(SetThreadPriority) NOTHING(SetUnhandledExceptionFilter) NOTHING(ShowWindow)
NOTHING(UpdateWindow) NOTHING(timeBeginPeriod) NOTHING(timeEndPeriod) NOTHING(timeGetDevCaps)
NOTHING(timeKillEvent) NOTHING(timeSetEvent) NOTHING(CoInitialize) NOTHING(CoInitializeEx)

FAILS(CoCreateInstance) FAILS(mciSendCommandA) FAILS(RegEnumValueA) 


IDENTIFIER(CLSID_AviSplitter) IDENTIFIER(CLSID_Colour) IDENTIFIER(CLSID_DirectMusicLoader) IDENTIFIER(CLSID_DirectMusicPerformance)
IDENTIFIER(CLSID_DirectMusicSegment) IDENTIFIER(CLSID_FilterGraph) IDENTIFIER(CLSID_NullRenderer) IDENTIFIER(CLSID_SampleGrabber)
IDENTIFIER(CLSID_WMAsfReader) IDENTIFIER(DS3DALG_HRTF_LIGHT) IDENTIFIER(FORMAT_VideoInfo) IDENTIFIER(GUID_DSFX_STANDARD_DISTORTION)
IDENTIFIER(GUID_DSFX_STANDARD_ECHO) IDENTIFIER(GUID_DSFX_STANDARD_I3DL2REVERB) IDENTIFIER(GUID_NOTIFICATION_SEGMENT) IDENTIFIER(GUID_PerfMasterVolume)
IDENTIFIER(IID_IBaseFilter) IDENTIFIER(IID_IBasicAudio) IDENTIFIER(IID_IDirectMusicLoader8) IDENTIFIER(IID_IDirectMusicPerformance8)
IDENTIFIER(IID_IDirectMusicSegment8) IDENTIFIER(IID_IDirectMusicSegmentState8) IDENTIFIER(IID_IDirectSound3DBuffer8)
IDENTIFIER(IID_IDirectSound3DListener8) IDENTIFIER(IID_IDirectSoundBuffer8) IDENTIFIER(IID_IDirectSoundFXDistortion8)
IDENTIFIER(IID_IDirectSoundFXEcho8) IDENTIFIER(IID_IDirectSoundFXI3DL2Reverb8) IDENTIFIER(IID_IFileSourceFilter) IDENTIFIER(IID_IGraphBuilder)
IDENTIFIER(IID_IGraphConfig) IDENTIFIER(IID_IMediaControl) IDENTIFIER(IID_IMediaEventEx) IDENTIFIER(IID_IMediaSeeking) IDENTIFIER(IID_ISampleGrabber)
IDENTIFIER(MEDIATYPE_Video)
