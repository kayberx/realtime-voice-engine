"""Summarize this run without sending requests. Only synthetic cases belong here."""
import array
import hashlib
import itertools
import json
import math
import statistics
import wave
from collections import Counter
from pathlib import Path

root=Path(__file__).resolve().parents[1]
runs=root/'runs'

def read(name):
    return json.loads((runs/name).read_text(encoding='utf8'))

def lines(name):
    return [json.loads(x) for x in (runs/name).read_text(encoding='utf8').splitlines()]

def distribution(xs):
    xs=sorted(xs)
    if not xs:
        return {'n':0}
    return {'n':len(xs),'p50':round(statistics.median(xs),2),'p95':round(xs[math.ceil(.95*len(xs))-1],2)}

def wave_gap(path):
    with wave.open(str(path)) as w:
        assert (w.getframerate(),w.getnchannels(),w.getsampwidth())==(16000,1,2)
        x=array.array('h',w.readframes(w.getnframes()))
        assert len(x)==w.getnframes() and max(map(abs,x))>=256
    # Both clauses are fixed. Compare equal search windows in the rendered PCM.
    mid=x[len(x)//4:len(x)*2//5]
    return max((sum(1 for _ in g) for silent,g in itertools.groupby(mid,lambda v:abs(v)<256) if silent),default=0)/16

def online(folders):
    records=[]
    for folder in folders:
        for row in lines(folder+'/stats.jsonl'):
            if 'error' not in row:
                assert row['http']==200 and row['mime'].startswith('text/event-stream') and row['stop'] and row['done']
                assert row['answer'] and not row['reason'] and row['firstMs']>0
                wave_gap(runs/folder/str(row['turn'])/'answer.wav')
            records.append(row)
    valid=[r for r in records if 'error' not in r]
    return dict(n=len(records),ok=len(valid),errors=dict(Counter(r['error'] for r in records if 'error' in r)),
                peakMB=max((r['peakMB'] for r in valid),default=None),
                loadMs=[round(r['loadMs'],2) for r in records if r.get('loadMs')],
                underflow=sum(r.get('underflow',0) for r in valid),
                **{key:distribution(r[key] for r in valid) for key in
                   ('firstMs','asrMs','cloudFirstMs','splitMs','ttsMs','queueMs')})

def summarize():
    result={}
    for name in ['baseline','pilot','measured','extra']:
        result[name]=online([name])
    result['batch']=online(['pilot','measured','extra'])
    ledger=list(map(int,(runs/'requests.txt').read_text().splitlines()))
    result['attempts']=len(ledger)
    result['maxPerMinute']=max(sum(t<=x<t+60000 for x in ledger) for t in ledger)
    assert len(ledger)<=63 and result['maxPerMinute']<=10
    assert len(ledger)==1+result['baseline']['n']+result['batch']['n']
    for folder in ['compare','tuned','final-compare']:
        rows=lines(folder+'/stats.jsonl')
        assert len(set(r['answer'] for r in rows))==1
        result[folder]={}
        for whole in [True,False]:
            group=[r for r in rows if r['whole']==whole]
            result[folder]['whole' if whole else 'stream']={
              'firstMs':distribution(r['firstMs'] for r in group),
              'gapMs':distribution(wave_gap(runs/folder/str(r['turn'])/'answer.wav') for r in group),
              'underflow':sum(r['underflow'] for r in group)}
    interruptions=lines('vad/stats.jsonl')
    ok=[r for r in interruptions if not r['miss']]
    result['interrupt']={
        'n':len(interruptions),'miss':len(interruptions)-len(ok),
        'resumed':sum(r['resumed'] for r in ok),'clipped':sum(not r['prerollOK'] for r in ok),
        **{k:distribution(r[k] for r in ok) for k in ['delayMs','vadMs','cancelMs']}}
    pauses=lines('vad/pause.jsonl')
    result['pause']={}
    for threshold in sorted({r['tail'] for r in pauses}):
        group=[r for r in pauses if r['tail']==threshold]
        result['pause'][str(threshold)]={'n':len(group),'cut':sum(r['cut'] for r in group),
            'waitMs':distribution(r['waitMs'] for r in group if not r['cut'])}
    echo=lines('guard/stats.jsonl')
    result['echo']={}
    for mode in range(3):
        pure=[r for r in echo if r['mode']==mode and not r['mixed']]
        mixed=[r for r in echo if r['mode']==mode and r['mixed']]
        assert len(pure)==len(mixed) and [x['seed'] for x in pure]==[x['seed'] for x in mixed]
        result['echo'][str(mode)]=dict(n=len(pure),falsePositive=sum(r['falsePositive'] for r in pure),
            miss=sum(r['miss'] for r in mixed),early=sum(r['early'] for r in mixed))
    result['soak']=read('soak.json')
    result['audio']=read('audio/stats.json')
    result['faults']=read('faults/result.json')
    result['binaries']={p.parent.name:hashlib.sha256(p.read_bytes()).hexdigest()
                        for p in sorted((root/'build').glob('*/voice.exe')) if p.parent.name in {'release','measure','soak'}}
    return result

if __name__=='__main__':
    report=summarize()
    output=runs/'summary.json'
    output.write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf8')
    print(output,report['batch']['n'],'attempts,',report['soak']['ticks'],'soak ticks')
