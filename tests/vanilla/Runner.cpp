/*
    Copyright 2016-2026 melonDS team

    This file is part of melonDS.

    melonDS is free software: you can redistribute it and/or modify it under
    the terms of the GNU General Public License as published by the Free
    Software Foundation, either version 3 of the License, or (at your option)
    any later version.

    melonDS is distributed in the hope that it will be useful, but WITHOUT ANY
    WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
    FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

    You should have received a copy of the GNU General Public License along
    with melonDS. If not, see http://www.gnu.org/licenses/.
*/

// The emulator core without a window, sound, files or a real clock, for tests
// that play the real game: the same input always gives the same result.
// ds.py is the other side of this.

#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "Args.h"
#include "Console.h"
#include "NDS.h"
#include "NDSCart.h"
#include "Platform.h"
#include "RTC.h"
#include "Savestate.h"

using namespace melonDS;

namespace melonDS::Platform
{
// Nothing here may depend on the PC: no files, no time of day
struct FileHandle {};
struct Thread { std::thread T; };
struct Semaphore { std::mutex M; std::condition_variable C; int Count = 0; };
struct Mutex { std::recursive_mutex M; };

void SignalStop(StopReason, void*) {}
std::string GetLocalFilePath(const std::string& name) { return name; }
FileHandle* OpenFile(const std::string&, FileMode) { return nullptr; }
FileHandle* OpenLocalFile(const std::string&, FileMode) { return nullptr; }
bool FileExists(const std::string&) { return false; }
bool LocalFileExists(const std::string&) { return false; }
bool CheckFileWritable(const std::string&) { return false; }
bool CheckLocalFileWritable(const std::string&) { return false; }
bool CloseFile(FileHandle*) { return true; }
bool IsEndOfFile(FileHandle*) { return true; }
bool FileReadLine(char*, int, FileHandle*) { return false; }
u64 FilePosition(FileHandle*) { return 0; }
bool FileSeek(FileHandle*, s64, FileSeekOrigin) { return false; }
void FileRewind(FileHandle*) {}
u64 FileRead(void*, u64, u64, FileHandle*) { return 0; }
bool FileFlush(FileHandle*) { return true; }
u64 FileWrite(const void*, u64, u64, FileHandle*) { return 0; }
u64 FileWriteFormatted(FileHandle*, const char*, ...) { return 0; }
u64 FileLength(FileHandle*) { return 0; }

void Log(LogLevel level, const char* fmt, ...)
{
    if (level < LogLevel::Warn) return;
    va_list args;
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
}

Thread* Thread_Create(std::function<void()> func) { return new Thread{std::thread(func)}; }
void Thread_Free(Thread* t) { delete t; }
void Thread_Wait(Thread* t) { t->T.join(); }
Semaphore* Semaphore_Create() { return new Semaphore; }
void Semaphore_Free(Semaphore* s) { delete s; }
void Semaphore_Reset(Semaphore* s) { std::lock_guard l(s->M); s->Count = 0; }
void Semaphore_Wait(Semaphore* s) { std::unique_lock l(s->M); s->C.wait(l, [&] { return s->Count > 0; }); s->Count--; }
bool Semaphore_TryWait(Semaphore* s, int ms)
{
    std::unique_lock l(s->M);
    if (!s->C.wait_for(l, std::chrono::milliseconds(ms), [&] { return s->Count > 0; })) return false;
    s->Count--;
    return true;
}
void Semaphore_Post(Semaphore* s, int count) { { std::lock_guard l(s->M); s->Count += count; } s->C.notify_all(); }
Mutex* Mutex_Create() { return new Mutex; }
void Mutex_Free(Mutex* m) { delete m; }
void Mutex_Lock(Mutex* m) { m->M.lock(); }
void Mutex_Unlock(Mutex* m) { m->M.unlock(); }
bool Mutex_TryLock(Mutex* m) { return m->M.try_lock(); }

void Sleep(u64) {}
u64 GetMSCount() { return 0; }
u64 GetUSCount() { return 0; }

void WriteGBASave(const u8*, u32, u32, u32, void*) {}
void WriteFirmware(const Firmware&, u32, u32, void*) {}
void WriteDateTime(int, int, int, int, int, int, void*) {}

void MP_Begin(void*) {}
void MP_End(void*) {}
int MP_SendPacket(u8*, int, u64, void*) { return 0; }
int MP_RecvPacket(u8*, u64*, void*) { return 0; }
int MP_SendCmd(u8*, int, u64, void*) { return 0; }
int MP_SendReply(u8*, int, u64, u16, void*) { return 0; }
int MP_SendAck(u8*, int, u64, void*) { return 0; }
int MP_RecvHostPacket(u8*, u64*, void*) { return 0; }
u16 MP_RecvReplies(u8*, u64, u16, void*) { return 0; }
int Net_SendPacket(u8*, int, void*) { return 0; }
int Net_RecvPacket(u8*, void*) { return 0; }

void Camera_Start(int, void*) {}
void Camera_Stop(int, void*) {}
void Camera_CaptureFrame(int, u32*, int, int, bool, void*) {}
void Mic_Start(void*) {}
void Mic_Stop(void*) {}
int Mic_ReadInput(s16*, int, void*) { return 0; }

struct AACDecoder {};
AACDecoder* AAC_Init() { return nullptr; }
void AAC_DeInit(AACDecoder*) {}
bool AAC_Configure(AACDecoder*, int, int) { return false; }
bool AAC_DecodeFrame(AACDecoder*, const void*, int, void*, int) { return false; }

bool Addon_KeyDown(KeyType, void*) { return false; }
void Addon_RumbleStart(u32, void*) {}
void Addon_RumbleStop(void*) {}
float Addon_MotionQuery(MotionQueryType, void*) { return 0; }

DynamicLibrary* DynamicLibrary_Load(const char*) { return nullptr; }
void DynamicLibrary_Unload(DynamicLibrary*) {}
void* DynamicLibrary_LoadFunction(DynamicLibrary*, const char*) { return nullptr; }
}

void melonDS::Platform::WriteNDSSave(const u8*, u32, u32, u32, void* userdata)
{
    if (userdata) ((Console*)userdata)->SaveWrites++;
}

std::unique_ptr<Console> InsertCart(const u8* rom, u32 romLen, const u8* save, u32 saveLen, int jit)
{
    auto con = std::make_unique<Console>();
    NDSArgs args;
    if (!jit) args.JIT = std::nullopt;
    con->DS = std::make_unique<NDS>(std::move(args), con.get());

    auto cart = NDSCart::ParseROM(rom, romLen, con.get());
    if (!cart) return nullptr;
    con->DS->SetNDSCart(std::move(cart));
    if (save) con->DS->SetNDSSave(save, saveLen);
    return con;
}

void PowerOn(Console& con, const std::function<void()>& beforeStart)
{
    con.DS->Reset();
    con.DS->RTC.SetDateTime(2026, 6, 1, 12, 0, 0);
    con.DS->SetupDirectBoot("game.nds");
    if (beforeStart) beforeStart();
    con.DS->Start();
}

// save may be null. The clock starts at noon on 1 June 2026 and runs with the
// emulated time.
API Console* ds_open(const u8* rom, u32 romLen, const u8* save, u32 saveLen, int jit)
{
    auto con = InsertCart(rom, romLen, save, saveLen, jit);
    if (con) PowerOn(*con);
    return con.release();
}

API void ds_close(Console* con) { delete con; }

// keys: a bit per button that is down, in the order of the DS's own register
// (A, B, Select, Start, Right, Left, Up, Down, R, L, X, Y). x < 0: not touched.
API void ds_frame(Console* con, u32 keys, int x, int y)
{
    con->DS->SetKeyMask(~keys & 0xFFF);
    if (x < 0) con->DS->ReleaseScreen();
    else con->DS->TouchScreen((u16)x, (u16)y);
    con->DS->RunFrame();
    con->DS->SPU.InitOutput();      // or the sound nobody hears piles up
}

// Main memory itself. Python reads and writes it directly
API u8* ds_ram(Console* con) { return con->DS->MainRAM; }
API u32 ds_ram_size(Console* con) { return con->DS->MainRAMMask + 1; }
// Call after writing code, which may have been translated already
API void ds_code_changed(Console* con, u32 addr, u32 len)
{
#ifdef JIT_ENABLED
    for (u32 a = addr & ~15u; a < addr + len; a += 16)
    {
        con->DS->JIT.CheckAndInvalidate<0, ARMJIT_Memory::memregion_MainRAM>(a);
        con->DS->JIT.CheckAndInvalidate<1, ARMJIT_Memory::memregion_MainRAM>(a);
    }
#endif
}

// Anywhere the ARM9 can reach, like its fast memory
API u32 ds_read(Console* con, u32 addr) { u32 v; con->DS->ARM9.DataRead32(addr, &v); return v; }
API u32 ds_reg(Console* con, int n) { return con->DS->ARM9.R[n]; }

// The save chip as it is now
API u32 ds_save(Console* con, u8* out, u32 len)
{
    u32 size = con->DS->GetNDSSaveLength();
    if (out && len >= size) memcpy(out, con->DS->GetNDSSave(), size);
    return size;
}
// Sets the hour on the DS's clock, on the same day
API void ds_set_hour(Console* con, int hour)
{
    int year, month, day, now, minute, second;
    con->DS->RTC.GetDateTime(year, month, day, now, minute, second);
    con->DS->RTC.SetDateTime(year, month, day, hour, 0, 0);
}
API u32 ds_save_writes(Console* con) { return con->SaveWrites; }

// Returns the size, and the bytes in out until the next call
API u32 ds_store_state(Console* con, const u8** out)
{
    Savestate state;
    con->DS->DoSavestate(&state);
    if (state.Error) return 0;
    con->State.assign((u8*)state.Buffer(), (u8*)state.Buffer() + state.Length());
    *out = con->State.data();
    return (u32)con->State.size();
}
API int ds_load_state(Console* con, const u8* data, u32 len)
{
    std::vector<u8> copy(data, data + len);
    Savestate state(copy.data(), len, false);
    if (state.Error) return 0;
    con->DS->DoSavestate(&state);
    return !state.Error;
}

// Both screens, 256x384, as BGRA
API int ds_screen(Console* con, u8* out)
{
    void *top = nullptr, *bottom = nullptr;
    if (!con->DS->GPU.GetFramebuffers(&top, &bottom) || !top) return 0;
    memcpy(out, top, 256 * 192 * 4);
    memcpy(out + 256 * 192 * 4, bottom, 256 * 192 * 4);
    return 1;
}
