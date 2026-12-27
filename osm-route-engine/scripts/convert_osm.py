"""Converts an Overpass JSON road extract into:
1) Compact C++ RoadGraph text format (data/udaipur_osm.graph)
2) Compact Web JSON format (web/udaipur_graph.json) for interactive Leaflet visualization.
Keeps the largest connected component so every node pair is routable.
"""
from collections import defaultdict, deque
import json
import math
from pathlib import Path
import sys


def haversine_m(lat1: float, lon1: float, lat2: float, lon2: float) -> float:
    r = 6371000.0
    p = math.pi / 180.0
    dlat = (lat2 - lat1) * p
    dlon = (lon2 - lon1) * p
    a = math.sin(dlat / 2) ** 2 + math.cos(lat1 * p) * math.cos(lat2 * p) * math.sin(dlon / 2) ** 2
    return 2.0 * r * math.atan2(math.sqrt(a), math.sqrt(max(0.0, 1.0 - a)))


def main():
    raw_path = Path(sys.argv[1])
    graph_out = Path(sys.argv[2])
    web_out = Path(sys.argv[3])

    data = json.loads(raw_path.read_text())
    raw_nodes = {}
    ways = []
    for el in data.get("elements", []):
        if el.get("type") == "node":
            raw_nodes[el["id"]] = (el["lat"], el["lon"])
        elif el.get("type") == "way" and el.get("nodes"):
            ways.append(el)

    adj = defaultdict(list)
    edge_pairs = []
    for w in ways:
        nds = w["nodes"]
        oneway = w.get("tags", {}).get("oneway") == "yes"
        for a, b in zip(nds, nds[1:]):
            if a in raw_nodes and b in raw_nodes and a != b:
                lat1, lon1 = raw_nodes[a]
                lat2, lon2 = raw_nodes[b]
                dist = haversine_m(lat1, lon1, lat2, lon2)
                adj[a].append(b)
                adj[b].append(a)
                edge_pairs.append((a, b, dist, oneway))

    # Largest undirected connected component
    visited = set()
    best_comp = []
    for nid in adj:
        if nid in visited:
            continue
        comp = []
        q = deque([nid])
        visited.add(nid)
        while q:
            u = q.popleft()
            comp.append(u)
            for v in adj[u]:
                if v not in visited:
                    visited.add(v)
                    q.append(v)
        if len(comp) > len(best_comp):
            best_comp = comp

    comp_set = set(best_comp)
    id_map = {osm_id: idx for idx, osm_id in enumerate(best_comp)}

    directed_edges = []
    undir_seen = set()
    web_edges = []
    for a, b, dist, _oneway in edge_pairs:
        if a in comp_set and b in comp_set:
            u, v = id_map[a], id_map[b]
            directed_edges.append((u, v, dist))
            directed_edges.append((v, u, dist))
            key = (min(u, v), max(u, v))
            if key not in undir_seen:
                undir_seen.add(key)
                web_edges.append([u, v, round(dist, 1)])

    graph_out.parent.mkdir(parents=True, exist_ok=True)
    with graph_out.open("w") as f:
        f.write(f"{len(best_comp)} {len(directed_edges)}\n")
        for osm_id in best_comp:
            lat, lon = raw_nodes[osm_id]
            f.write(f"{lat:.7f} {lon:.7f}\n")
        for u, v, dist in directed_edges:
            f.write(f"{u} {v} {dist:.3f}\n")

    web_out.parent.mkdir(parents=True, exist_ok=True)
    web_nodes = [[round(raw_nodes[osm_id][0], 6), round(raw_nodes[osm_id][1], 6)] for osm_id in best_comp]
    web_out.write_text(json.dumps({"city": "Udaipur, Rajasthan (OSM)", "nodes": web_nodes, "edges": web_edges}))
    print(f"Converted Udaipur OSM graph: {len(best_comp)} nodes, {len(directed_edges)} directed edges ({len(web_edges)} segments)")


if __name__ == "__main__":
    main()
