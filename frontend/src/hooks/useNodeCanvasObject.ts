// src/hooks/useNodeCanvasObject.ts
import { useCallback } from 'react';
import type { AlgorithmMode, GraphNode } from '../types';

const AUTHOR_RADIUS = 6;
const COMMUNITY_RADIUS = AUTHOR_RADIUS * 1.5; // 9
const NEUTRAL_COLOR = '#8c8c8c';

const isCommunityNode = (n: GraphNode): boolean =>
  String(n?.id ?? '').startsWith('community-');

export interface UseNodeCanvasObjectParams {
  algorithmMode: AlgorithmMode;
  highlightedNodeIds: ReadonlySet<string>;
  semanticAuthorIds: ReadonlySet<string>;
  mainSearchNodeId: string | null;
  communityColorMap: ReadonlyMap<number, string>;
  drilldownColors: ReadonlyMap<number, string>;
  drilldownActive: boolean;
  memberships: ReadonlyMap<string, number[]>;
  // FIX: пунктирная обводка (например, авторы выбранного кластера в Leiden).
  dashedNodeIds?: ReadonlySet<string>;
}

export function useNodeCanvasObject({
  algorithmMode,
  highlightedNodeIds,
  semanticAuthorIds,
  mainSearchNodeId,
  communityColorMap,
  drilldownColors,
  drilldownActive,
  memberships,
  dashedNodeIds,
}: UseNodeCanvasObjectParams) {
  return useCallback(
    (
      node: GraphNode,
      ctx: CanvasRenderingContext2D,
      scale: number
    ) => {
      const isCommunity =
        isCommunityNode(node) && algorithmMode === 'bigclam';
      const baseRadius = isCommunity ? COMMUNITY_RADIUS : AUTHOR_RADIUS;
      const x = node.x ?? 0;
      const y = node.y ?? 0;
      const highlighted = highlightedNodeIds.has(String(node.id));
      const dashed = dashedNodeIds?.has(String(node.id)) ?? false;
      const isMain =
        mainSearchNodeId != null && String(node.id) === mainSearchNodeId;

      let fillColor: string | null = null;
      let sectorColors: string[] | null = null;

      if (isCommunity) {
        const cid = node.community_id;
        fillColor =
          cid != null && communityColorMap.has(cid)
            ? communityColorMap.get(cid)!
            : '#eb2f96';
      } else if (algorithmMode === 'bigclam' && drilldownActive) {
        const comms = memberships.get(String(node.id)) ?? [];
        const matched = comms.filter((c) => drilldownColors.has(c));
        if (matched.length === 0) {
          fillColor = NEUTRAL_COLOR;
        } else if (matched.length === 1) {
          fillColor = drilldownColors.get(matched[0])!;
        } else {
          sectorColors = matched.map((c) => drilldownColors.get(c)!);
        }
      } else if (node.community_id != null &&
          (algorithmMode !== 'bigclam' || semanticAuthorIds.size > 0)) {
        fillColor = `hsl(${(node.community_id * 137.508) % 360} 70% 55%)`;
      } else {
        fillColor = node.type === 'project' ? '#52c41a' : '#1890ff';
      }

      if (sectorColors && sectorColors.length > 1) {
        const n = sectorColors.length;
        const step = (2 * Math.PI) / n;
        const startOffset = -Math.PI / 2;
        for (let i = 0; i < n; i++) {
          ctx.beginPath();
          ctx.moveTo(x, y);
          ctx.arc(
            x,
            y,
            baseRadius,
            startOffset + i * step,
            startOffset + (i + 1) * step
          );
          ctx.closePath();
          ctx.fillStyle = sectorColors[i];
          ctx.fill();
        }
      } else {
        ctx.beginPath();
        ctx.arc(x, y, baseRadius, 0, 2 * Math.PI);
        ctx.fillStyle = fillColor ?? NEUTRAL_COLOR;
        ctx.fill();
      }

      if (dashed || highlighted || isMain) {
        ctx.setLineDash([4 / scale, 3 / scale]);
        ctx.strokeStyle = '#ffffff';
        ctx.lineWidth = Math.max(1.5, 2.5 / scale);
      } else {
        ctx.setLineDash([]);
        ctx.strokeStyle = '#ffffff';
        ctx.lineWidth = Math.max(0.5, 1.5 / scale);
      }
      ctx.beginPath();
      ctx.arc(x, y, baseRadius, 0, 2 * Math.PI);
      ctx.stroke();
      ctx.setLineDash([]);

      if (semanticAuthorIds.has(String(node.id))) {
        ctx.beginPath();
        ctx.arc(x, y, baseRadius + 3 / scale, 0, 2 * Math.PI);
        ctx.strokeStyle = '#ffdb70';
        ctx.lineWidth = 2.5 / scale;
        ctx.stroke();
      }

      const label = node.name || '';
      const fontSize = Math.max(4, (isCommunity ? 10 : 12) / scale);
      if (scale >= (isCommunity ? 0.5 : 0.8) && label) {
        ctx.fillStyle = '#fff';
        ctx.font = `bold ${fontSize}px sans-serif`;
        ctx.textAlign = 'center';
        ctx.textBaseline = 'middle';
        ctx.fillText(
          label,
          x,
          y + (isCommunity ? -2 : baseRadius + 10 / scale)
        );
        if (isCommunity && node.memberCount) {
          ctx.font = `${fontSize * 0.8}px sans-serif`;
          ctx.fillText(`(${node.memberCount})`, x, y + 9 / scale);
        }
      }
    },
    [
      algorithmMode,
      highlightedNodeIds,
      semanticAuthorIds,
      mainSearchNodeId,
      communityColorMap,
      drilldownColors,
      drilldownActive,
      memberships,
      dashedNodeIds,
    ]
  );
}