import re, statistics
log = open(r"D:/Games/GTA/vodka-amd/mods/RockstarEditor/RockstarEditor.log", encoding="utf-8", errors="replace").read().splitlines()
rows=[]
for ln in log:
    m = re.search(r"sync: tick\s+([\d.]+) frame \d+ clip\s+([\d.]+) sample \d+: the recording has it at ([-\d.]+) ([-\d.]+) ([-\d.]+); it is at ([-\d.]+) ([-\d.]+) ([-\d.]+); seated (\d)", ln)
    if not m: continue
    t=float(m.group(1)); clip=float(m.group(2))
    rx,ry,rz=float(m.group(3)),float(m.group(4)),float(m.group(5))
    bx,by,bz=float(m.group(6)),float(m.group(7)),float(m.group(8))
    dz=bz-rz
    rows.append((clip,dz))
seg=[(c,d) for c,d in rows if 24.0<=c<=34.5]
print("total ticks in window:", len(seg))
jump=None
for c,d in seg:
    if d>0.3:
        jump=c; break
print("first clip with dz>0.3:", jump)
pre=[d for c,d in seg if jump and c<jump]
post=[d for c,d in seg if jump and c>=jump]
def stats(name,a):
    if not a:
        print(name,"empty"); return
    print(f"{name}: n={len(a)} mean={statistics.mean(a):.3f} min={min(a):.3f} max={max(a):.3f} stdev={statistics.pstdev(a):.3f}")
stats("PRE (standing) dz", pre)
stats("POST (ragdoll) dz", post)
deltas=[post[i+1]-post[i] for i in range(len(post)-1)]
if deltas:
    big=[(round(seg[i][0],3), round(deltas[i],3)) for i in range(len(deltas)) if abs(deltas[i])>0.05]
    print("post tick-to-tick dz changes > 0.05m:", big[:40])
    print("max abs tick delta:", round(max(abs(d) for d in deltas),3))
print("--- transition ticks (|clip-jump|<0.5) ---")
for c,d in seg:
    if jump and abs(c-jump)<0.5:
        print(f"clip {c:.3f} dz {d:+.3f}")