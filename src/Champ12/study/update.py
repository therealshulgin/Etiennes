"""Bundle the existing validated tables for offline viewing in a browser."""
import argparse, csv, json
from pathlib import Path

def build(data):
    session = json.loads((data/'run.json').read_text(encoding='utf-8'))
    payload = {'run': session}
    for key in ('summary','ablation','motion','images','historical','runs','context','studio'):
        path = data/(key+'.csv')
        if not path.exists():
            if key in ('historical','context','studio'):
                continue
            raise FileNotFoundError(path)
        with path.open(encoding='utf-8-sig',newline='') as f:
            payload[key] = list(csv.DictReader(f))
    (data/'results.js').write_text('window.CHAMP = '+json.dumps(payload,ensure_ascii=True,indent=2)+';\n',encoding='utf-8')
    print(session['gpu'], ', '.join(payload))

if __name__ == '__main__':
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument('--docs',type=Path,default=Path(__file__).resolve().parents[1]/'Report'/'docs')
    build(args.parse_args().docs/'data')
