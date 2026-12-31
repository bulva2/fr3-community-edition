/* The 64-bit build's crash handler, in place of winmain.c's, which reads the 32-bit registers: writes the exception and the calls that led to it,
   with file and line from fr3_x64.pdb, to x64crash.log. Compiled with the real Windows headers. */
#include <windows.h>
#include <dbghelp.h>
#include <stdio.h>

static void write_frame(FILE *file, HANDLE process, DWORD64 address)
{
	char buffer[sizeof(SYMBOL_INFO) + 256];
	SYMBOL_INFO *symbol = (SYMBOL_INFO *)buffer;
	IMAGEHLP_LINE64 line;
	DWORD64 offset = 0;
	DWORD column = 0;

	memset(buffer, 0, sizeof(buffer));
	memset(&line, 0, sizeof(line));
	symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
	symbol->MaxNameLen = 255;
	line.SizeOfStruct = sizeof(line);
	fprintf(file, "%016llx", address);
	if (SymFromAddr(process, address, &offset, symbol))
		fprintf(file, " %s+0x%llx", symbol->Name, offset);
	if (SymGetLineFromAddr64(process, address, &column, &line))
		fprintf(file, " %s:%lu", line.FileName, line.LineNumber);
	fputc('\n', file);
}

static LONG WINAPI x64_crash_handler(EXCEPTION_POINTERS *info)
{
	static LONG entered;
	HANDLE process = GetCurrentProcess();
	EXCEPTION_RECORD *record = info->ExceptionRecord;
	CONTEXT context = *info->ContextRecord;
	STACKFRAME64 frame;
	FILE *file;
	int count;

	if (InterlockedExchange(&entered, 1))
		return EXCEPTION_EXECUTE_HANDLER;
	file = fopen("x64crash.log", "w");
	if (!file)
		return EXCEPTION_EXECUTE_HANDLER;
	fprintf(file, "exception %08lx", record->ExceptionCode);
	if (record->ExceptionCode == EXCEPTION_ACCESS_VIOLATION)
		fprintf(file, " %s %016llx", record->ExceptionInformation[0] ? "writing" : "reading", record->ExceptionInformation[1]);
	fprintf(file, "\nrax %016llx rbx %016llx rcx %016llx rdx %016llx\nrsi %016llx rdi %016llx rbp %016llx rsp %016llx\n"
		"r8  %016llx r9  %016llx r10 %016llx r11 %016llx\nr12 %016llx r13 %016llx r14 %016llx r15 %016llx\n",
		context.Rax, context.Rbx, context.Rcx, context.Rdx, context.Rsi, context.Rdi, context.Rbp, context.Rsp,
		context.R8, context.R9, context.R10, context.R11, context.R12, context.R13, context.R14, context.R15);
	fflush(file);
	SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME);
	SymInitialize(process, NULL, TRUE);
	if (!context.Rip)	/* a call through a null pointer: go on from the return address */
	{
		context.Rip = *(DWORD64 *)context.Rsp;
		context.Rsp += 8;
	}
	memset(&frame, 0, sizeof(frame));
	frame.AddrPC.Offset = context.Rip;
	frame.AddrFrame.Offset = context.Rbp;
	frame.AddrStack.Offset = context.Rsp;
	frame.AddrPC.Mode = frame.AddrFrame.Mode = frame.AddrStack.Mode = AddrModeFlat;
	for (count = 0; count < 40 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, GetCurrentThread(), &frame, &context, NULL,
		SymFunctionTableAccess64, SymGetModuleBase64, NULL) && frame.AddrPC.Offset; count++)
		write_frame(file, process, frame.AddrPC.Offset);
	fclose(file);
	return EXCEPTION_EXECUTE_HANDLER;
}

void *x64_low(void *pointer)
{
	if ((unsigned __int64)pointer > 0x7fffffff)
	{
		MessageBoxA(NULL, "The game has no memory left below 2 GB, where its data has to be. Lower resolution or anti-aliasing needs less.", "FR3", MB_ICONERROR | MB_TOPMOST | MB_SETFOREGROUND);
		ExitProcess(1);
	}
	return pointer;
}

void x64_install_crash_handler(void)
{
	int on_the_stack;

	x64_low(&on_the_stack);
	SetUnhandledExceptionFilter(x64_crash_handler);
}
