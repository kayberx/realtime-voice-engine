"""Mix no external media. Place three synthesized inputs on a continuous clock."""
import array
import json
from pathlib import Path
import wave
import sys

folder=Path('tests/fixtures')
def clip(n):
    with wave.open(str(folder/f'q{n}.wav')) as f:
        return array.array('h',f.readframes(f.getnframes()))

def trim(x):
    a=next(i for i,v in enumerate(x) if abs(v)>=256)
    b=next(i for i,v in enumerate(reversed(x)) if abs(v)>=256)
    return x[a:len(x)-b]

dest=Path(sys.argv[1])
dest.mkdir(parents=True,exist_ok=True)
if '--check' in sys.argv:
    r=json.loads((dest/'stats.json').read_text(encoding='utf8'))
    assert r['turns']==3 and r['cancels']>=1 and not r['errors'],r
    assert '等等' in r['questions'][1] and '器材' in r['questions'][2],r
    events=[json.loads(line) for line in (dest/'events.jsonl').read_text().splitlines()]
    current=0
    for e in events:
        if e['event']=='Capturing':
            current=e['turn']
        if e['event']=='frame':
            assert e['sourceTurn']==current
    print('Live test OK')
else:
    inputs=[(0,clip(1)),(8700,clip(2)),(18600,trim(clip(6))+array.array('h',[0])*6720+trim(clip(7)))]
    x=array.array('h')
    for ms,c in inputs:
        x.extend(array.array('h',[0])*(ms*16-len(x)))
        x.extend(c)
    with wave.open(str(dest/'input.wav'),'wb') as w:
        w.setparams((1,2,16000,0,'NONE','not compressed'))
        w.writeframes(x.tobytes())
