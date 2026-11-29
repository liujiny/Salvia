"""Check a cold Xbox 360 Muchi Muchi Pork! stage-one music and frame trace."""
import re
import sys
from pathlib import Path

text = Path(sys.argv[1]).read_text()
assert re.search(r"game=mmpork interval_frames=14000 ", text)
watch = re.search(r"core_drop_watch frames=13940 invalid=0 .*?count=0 .*?peak_ms=([0-9.]+)", text)
assert watch and float(watch[1]) < 16.95
rows = re.findall(r"music frame=(\d+) active=(\w+) seq_active=\w+ (\w+)/(\w+)/(\w+)", text)
assert [int(row[0]) for row in rows] == list(range(60, 14001, 60))
# Channel zero plays the stage track followed by the midboss cue and reprise.
seqs = [int(seq, 16) for _, mask, seq, _, level in rows if int(mask, 16) & 1 and int(level, 16)]
cursor = iter(seqs)
for cue in (0, 1, 19, 20, 1):
    assert cue in cursor, f"missing music cue {cue}"
print(f"PASS {len(rows)} music samples, stage continuation and midboss reprise, peak {watch[1]} ms")
