// A small BBCut2 cut procedure: play the loop straight, and now and then (chance), or
// while held, repeat the slice at the current position.
BeatRepeatProc : BBCutProc {
	var <>size = 0.25, <>repeats = 4, <>chance = 0.0, <>hold = false, <>loopBeats = 4;
	var heldPos;

	chooseblock {
		var left, len, repeating;
		if((currphraselength - phrasepos) < 0.001, { this.newPhraseAccounting(loopBeats) });
		left = currphraselength - phrasepos;
		repeating = hold or: { chance.coin };
		len = if(repeating, { if(hold, { size }, { size * repeats }) }, { 0.5 }).min(left);

		if(hold, {
			// stay on the slice that was playing when the hold began
			heldPos = heldPos ?? { phrasepos / currphraselength };
			bbcutsynth.setoffset(heldPos);
		}, {
			heldPos = nil;
		});

		cuts = if(repeating, {
			Array.fill((len / size - 0.001).ceil.asInteger.max(1), { |i| size.min(len - (i * size)) })
		}, {
			[len]
		});
		blocklength = len;
		this.updateblock;
		this.endBlockAccounting;
	}
}
