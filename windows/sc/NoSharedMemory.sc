// Windows only, and only with a MinGW-built server (run.ps1 then adds this folder to sclang's
// include paths). Such a scsynth is built with MinGW while sclang is the official MSVC build, and the
// two disagree about the layout of their shared memory, which freezes sclang right after
// the server boots. Without it, Bus:getSynchronous / setSynchronous do not work, which
// Engine_PolySub and the amp_in / amp_out polls use. build-scsynth-msvc.ps1 gives a server
// that needs none of this.
+ Server {
	connectSharedMemory {}
}
