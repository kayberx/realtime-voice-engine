from pathlib import Path
import tarfile
for name, dest in [('runtime/sherpa.tar.bz2','runtime'),('models/tts.tar.bz2','models/tts')]:
    with tarfile.open(name) as archive:
        for item in archive:
            if not item.isfile():
                continue
            item.name = item.name.split('/',1)[1]
            if dest=='runtime' and not ('c-api' in item.name or item.name.endswith('onnxruntime.dll')):
                continue
            if item.name.endswith('onnxruntime.dll'):
                item.name='lib/onnxruntime.dll'
            archive.extract(item, dest, filter='data')
