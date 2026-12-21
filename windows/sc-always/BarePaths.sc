// Windows (windows/run.ps1). engines send matron messages such as "position", without the
// leading slash. a norns takes them; the liblo on Windows throws them away. they go out as
// "/_bare/position", which matron (osc.cc) hands to the script as "position" again
+ NetAddr {
	prSendAsWritten { arg ... args;
		_NetAddr_SendMsg
		^this.primitiveFailed
	}

	sendMsg { arg ... args;
		var path = args[0].asString;
		if(port == 10111 and: { path[0] != $/ }) { args[0] = ("/_bare/" ++ path).asSymbol };
		^this.prSendAsWritten(*args)
	}
}
