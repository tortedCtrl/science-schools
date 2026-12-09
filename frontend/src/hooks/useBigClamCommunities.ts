// src/hooks/useBigClamCommunities.ts
import { useMemo } from 'react';
import type { GraphData, GraphNode } from '../types';
import { getLinkId } from '../utils/graph';

/**
 * Строит узлы-сообщества BigCLAM из авторов и memberships.
 *
 * Бэкенд BigCLAM отдаёт только авторов; сообщества строятся на фронте:
 *  - узел community-<cid> на каждый community_id из memberships;
 *  - memberCount — число авторов в сообществе;
 *  - связи между сообществами — по авторским рёбрам, соединяющим
 *    участников разных сообществ.
 *
 * Раскрытия сообществ нет (плоский BigCLAM).
 */
export function useBigClamCommunities(
  rawGraph: GraphData,
  memberships: ReadonlyMap<string, number[]>
): GraphData {
  return useMemo(() => {
    // community_id -> множество author id
    const communityMembers = new Map<number, Set<string>>();
    for (const [authorId, comms] of memberships) {
      for (const cid of comms) {
        if (!communityMembers.has(cid)) {
          communityMembers.set(cid, new Set());
        }
        communityMembers.get(cid)!.add(authorId);
      }
    }

    const communityNodes: GraphNode[] = [];
    for (const [cid, members] of communityMembers) {
      communityNodes.push({
        id: `community-${cid}`,
        name: `Сообщество ${cid}`,
        community_id: cid,
        type: 'community',
        memberCount: members.size,
      } as GraphNode);
    }

    // Связи между сообществами: если есть авторское ребро между
    // участниками разных сообществ — сообщества связаны.
    const seen = new Set<string>();
    const communityLinks: GraphData['links'] = [];
    for (const link of rawGraph.links) {
      const s = getLinkId(link.source);
      const t = getLinkId(link.target);
      const sc = memberships.get(s) ?? [];
      const tc = memberships.get(t) ?? [];
      for (const cs of sc) {
        for (const ct of tc) {
          if (cs === ct) continue;
          const lo = Math.min(cs, ct);
          const hi = Math.max(cs, ct);
          const key = `${lo}-${hi}`;
          if (seen.has(key)) continue;
          seen.add(key);
          communityLinks.push({
            source: `community-${lo}`,
            target: `community-${hi}`,
            isHidden: false,
          });
        }
      }
    }

    return { nodes: communityNodes, links: communityLinks };
  }, [rawGraph, memberships]);
}




