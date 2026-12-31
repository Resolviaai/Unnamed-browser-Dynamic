"""Compare local optimized builds with --bench enabled. Never uses a signed-in profile."""
from pathlib import Path
import argparse, json, statistics, subprocess, tempfile, time

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('builds', type=Path, nargs='+')
    parser.add_argument('--runs', type=int, default=20)
    parser.add_argument('--output', type=Path, required=True)
    args=parser.parse_args()
    fixture=(Path(__file__).resolve().parents[2]/'Tests/FieldFixtures/amazon-search.html').as_uri()
    args.output.parent.mkdir(parents=True,exist_ok=True)
    entries=[]
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
        for mode, runs in [('blank',args.runs),('400',5),('fixture',3),('private',2)]:
            for i in range(runs):
                # Alternate order to reduce cache and machine load bias.
                for exe in (args.builds if i%2==0 else args.builds[::-1]):
                    sub=Path(tmp)/str(len(entries))
                    sub.mkdir()
                    out=sub/'test.json'
                    cmd=([str(exe),'--blank-bench',str(out),'--tabs','1' if mode=='blank' else '400','--hold-ms','300']
                         if mode in ('blank','400') else [str(exe),'--bench',fixture,str(out),'--hold-ms','800'])
                    if mode=='private': cmd+=['--private']
                    start=time.monotonic()
                    result=subprocess.run(cmd,timeout=45)
                    wall=round((time.monotonic()-start)*1000)
                    entry=json.loads(out.read_text()) if out.exists() else {}
                    entry.update(mode=mode,exe=exe.name,wall=wall,rc=result.returncode)
                    entries.append(entry)
                    args.output.write_text(json.dumps(entries,indent=2))
                    if result.returncode or not entry.get('memory',{}).get('allReportedPidsSampled'): raise RuntimeError(entry)
                    if mode=='private' and not(entry['privateVerified'] and entry['actualPrivate'] and entry['passwordAutosave'] is False): raise RuntimeError('Private mode verification failed')
            for exe in args.builds:
                items=[item for item in entries if item['exe']==exe.name and item['mode']==mode]
                print(exe.name,mode,len(items),'median window ms, navigation start/end ms, private commit and private WS MiB, PID counts',
                      *(round(statistics.median(v[k] for v in items),2) for k in ['windowMs','navigationStartMs','navigationEndMs']),
                      *(round(statistics.median(v['memory'][k] for v in items)/1048576,2) for k in ['privateBytes','privateWorkingSetBytes']),
                      [v['memory']['sampledCount'] for v in items],flush=True)

if __name__ == '__main__':
    main()
