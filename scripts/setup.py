"""Fetch pinned CPU speech dependencies, checking every file before use."""
from pathlib import Path
import hashlib
import subprocess
import sys
import os

root = Path(__file__).resolve().parents[1]
os.chdir(root)
github = 'https://github.com/k2-fsa/sherpa-onnx/releases/download/'
asr = 'https://huggingface.co/csukuangfj/sherpa-onnx-sense-voice-zh-en-ja-ko-yue-2024-07-17/resolve/main/'
files = [
    ('runtime/sherpa.tar.bz2',github+'v1.12.20/sherpa-onnx-v1.12.20-win-x64-shared.tar.bz2','2aa9c11f13d6a20308afedcaa8c04a678a1aaebc206b7609e4df7d7910582f56'),
    ('models/tts.tar.bz2',github+'tts-models/vits-zh-hf-fanchen-C.tar.bz2','523aae3e6cf1bef3c05e2b0105d1ee15d53987a3bb559f78ba84fb7c4f990bd6'),
    ('models/asr/model.int8.onnx',asr+'model.int8.onnx','c71f0ce00bec95b07744e116345e33d8cbbe08cef896382cf907bf4b51a2cd51'),
    ('models/asr/tokens.txt',asr+'tokens.txt','f449eb28dc567533d7fa59be34e2abca8784f771850c78a47fb731a31429a1dc'),
]
for name,url,expected in files:
    target=Path(name)
    target.parent.mkdir(exist_ok=True, parents=True)
    if not target.exists() and '--verify' not in sys.argv:
        partial=target.with_suffix(target.suffix+'.part')
        subprocess.run(['curl.exe','--fail','--location','--retry','2','-C','-','-o',str(partial),url],check=True)
        target=partial
    with target.open('rb') as f:
        if hashlib.file_digest(f,'sha256').hexdigest()!=expected:
            raise ValueError(f'unexpected hash: {target}')
    if target!=Path(name):
        target.rename(name)
    print('verified',name)
if '--verify' not in sys.argv:
    subprocess.run([sys.executable,'scripts/unpack.py'],check=True)
