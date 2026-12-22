"""Frame time summary of PresentMon CSVs. Usage: python stats.py a.csv [b.csv ...]"""
import csv
import statistics
import sys


def pct(xs, p):
    xs = sorted(xs)
    return xs[min(len(xs) - 1, int(p / 100 * len(xs)))]


def col(rows, name):
    return [float(r[name]) for r in rows if r.get(name) not in (None, "", "NA")]


def summary(path):
    with open(path, newline="") as f:
        rows = list(csv.DictReader(f))
    ft = col(rows, "MsBetweenPresents")
    cpu, gpu = col(rows, "MsCPUBusy"), col(rows, "MsGPUBusy")
    return (f"{path}\n  frames={len(ft)} avg_fps={1000 / statistics.mean(ft):.2f} "
            f"ft p50={pct(ft, 50):.2f} p99={pct(ft, 99):.2f} p99.9={pct(ft, 99.9):.2f} max={max(ft):.2f} ms "
            f">20ms={sum(x > 20 for x in ft)} >33ms={sum(x > 33 for x in ft)} stdev={statistics.pstdev(ft):.3f}\n"
            f"  cpu_busy p50={pct(cpu, 50):.2f} p99={pct(cpu, 99):.2f}  gpu_busy p50={pct(gpu, 50):.2f} p99={pct(gpu, 99):.2f} ms")


if __name__ == "__main__":
    assert pct([1, 2, 3, 4], 50) == 3 and pct([5], 99.9) == 5
    for p in sys.argv[1:]:
        print(summary(p))
