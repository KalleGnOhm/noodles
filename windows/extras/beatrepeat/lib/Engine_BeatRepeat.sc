// Beat repeat for norns, built on BBCut2 (Nick Collins, GPL).
Engine_BeatRepeat : CroneEngine {
	var buf, cut, extclock, group, cutgroup, proc;
	var bpm = 120, amp = 0.8, loopBeats = 4, running = false;

	*new { arg context, doneCallback;
		^super.new(context, doneCallback);
	}

	alloc {
		// the same definitions BBCut2 writes to disk, sent to the running server
		[1, 2].do { |n|
			SynthDef(("cb1playbuf" ++ n).asSymbol, { |bufnum = 0, outbus = 0, rate = 1, startPos = 0, trig = 1|
				Out.ar(outbus, PlayBuf.ar(n, bufnum, BufRateScale.kr(bufnum) * rate, InTrig.kr(trig), startPos, 1));
			}).add;
			SynthDef(("cutmixer" ++ n).asSymbol, { |outbus = 0, inbus = 0, amp = 1.0, pan = 0.0|
				var sig = amp * In.ar(inbus, n);
				if(n == 1, { sig = Pan2.ar(sig, pan) });
				Out.ar(outbus, sig);
			}).add;
		};
		proc = BeatRepeatProc.new;
		context.server.sync;

		this.addCommand(\demo, "s", { |msg| this.makeDemo(msg[1].asString) });
		this.addCommand(\loop, "si", { |msg| this.load(msg[1].asString, msg[2]) });
		this.addCommand(\start, "", { this.start });
		this.addCommand(\stop, "", { this.stop });
		this.addCommand(\bpm, "f", { |msg|
			bpm = msg[1];
			if(extclock.notNil, { extclock.tempo = bpm / 60 });
		});
		this.addCommand(\amp, "f", { |msg|
			amp = msg[1];
			if(cutgroup.notNil, { cutgroup.amp_(amp) });
		});
		this.addCommand(\size, "f", { |msg| proc.size = msg[1] });
		this.addCommand(\repeats, "i", { |msg| proc.repeats = msg[1] });
		this.addCommand(\chance, "f", { |msg| proc.chance = msg[1] });
		this.addCommand(\hold, "i", { |msg| proc.hold = (msg[1] > 0) });
	}

	// one bar of kick, snare and hat at 120 bpm, written to a file
	makeDemo { |path|
		var sr = 44100, beat = 22050, data = FloatArray.newClear(beat * 4), file;
		var add = { |at, len, func|
			var start = (at * beat).asInteger;
			(len * sr).asInteger.do { |i|
				var j = start + i;
				if(j < data.size, { data[j] = (data[j] + func.(i / sr)).clip(-1, 1) });
			};
		};
		[0, 2, 2.5].do { |b| add.(b, 0.2, { |t| sin(2pi * (50 * t + (2 * (1 - exp(t.neg * 40))))) * exp(t.neg * 18) * 0.8 }) };
		[1, 3].do { |b| add.(b, 0.2, { |t| (1.0.rand2 * 0.5 + (sin(2pi * 185 * t) * 0.3)) * exp(t.neg * 22) }) };
		8.do { |i| add.(i * 0.5, 0.05, { |t| 1.0.rand2 * exp(t.neg * 90) * 0.25 }) };
		file = SoundFile.new.headerFormat_("WAV").sampleFormat_("int16").numChannels_(1).sampleRate_(sr);
		if(file.openWrite(path), {
			file.writeData(data);
			file.close;
		}, {
			("BeatRepeat: cannot write " ++ path).postln;
		});
	}

	load { |path, beats|
		var wasRunning = running;
		this.stop;
		loopBeats = beats;
		BBCutBuffer.read(context.server, path, action: { |b|
			if(buf.notNil, { buf.free });
			b.beatlength_(beats);
			b.events_(nil);
			buf = b;
			("BeatRepeat: loaded " ++ path).postln;
			if(wasRunning, { this.start });
		});
	}

	start {
		var chans;
		if(buf.isNil, { ^this });
		this.stop;
		chans = buf.numChannels.min(2);
		group = Group.new(context.xg);
		cutgroup = CutGroup([CutBuf1(buf), CutMixer(context.out_b.index, amp)], group, nil, chans);
		proc.loopBeats = loopBeats;
		proc.initBBCutProc;
		extclock = ExternalClock(TempoClock(bpm / 60)).play;
		cut = BBCut2(cutgroup, proc).play(extclock);
		running = true;
	}

	stop {
		if(running, {
			cut.stop;
			extclock.stop;
			cutgroup.free;
			group.free;
			cut = nil;
			extclock = nil;
			cutgroup = nil;
			running = false;
		});
	}

	free {
		this.stop;
		if(buf.notNil, { buf.free; buf = nil });
	}
}
