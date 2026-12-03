// src/components/GraphView/GraphView.tsx
import { useEffect } from 'react';
import ForceGraph2D from 'react-force-graph-2d';
import type { GraphViewProps } from './GraphView.types';
import type { GraphLink, GraphNode } from '../../types';

const LABEL_FADE_START = 1;
const LABEL_FADE_END = 1.5;
const BASE_RADIUS_PX = 8;
const RADIUS_SHRINK = -0.25;
const MAX_ZOOM = 4;
const MIN_ZOOM = 0.35;

export function GraphView({
  graphData,
  viewportSize,
  viewportRef,
  colorMode,
  highlightCluster,
  onNodeClick,
  onNodeRightClick,
  onBackgroundClick,
  graphRef,
  nodeCanvasObject,
  onRenderFramePost,
  linkColor,
  linkWidth,
  linkDirectionalParticles,
  minZoom = MIN_ZOOM,
  maxZoom = MAX_ZOOM,
  onZoom,
}: GraphViewProps) {
  // Блокируем зум страницы над графом.
  useEffect(() => {
    const el = viewportRef.current;
    if (!el) return;
    const handler = (e: WheelEvent) => e.preventDefault();
    el.addEventListener('wheel', handler, { passive: false });
    return () => el.removeEventListener('wheel', handler);
  }, [viewportRef]);

  // Гасим системное контекстное меню над графом (ПКМ используется для выделения).
  useEffect(() => {
    const el = viewportRef.current;
    if (!el) return;
    const handler = (e: MouseEvent) => e.preventDefault();
    el.addEventListener('contextmenu', handler);
    return () => el.removeEventListener('contextmenu', handler);
  }, [viewportRef]);

  const defaultNodeCanvasObject = (
    node: GraphNode,
    ctx: CanvasRenderingContext2D,
    globalScale: number
  ) => {
    const label = node.name || '';
    const posX = node.x ?? 0;
    const posY = node.y ?? 0;

    const radius =
    BASE_RADIUS_PX / Math.pow(Math.max(globalScale, 0.05), RADIUS_SHRINK);

    ctx.beginPath();
    ctx.arc(posX, posY, radius, 0, 2 * Math.PI, false);

    if (highlightCluster) {
      const communityId = node.community_id;
      ctx.fillStyle =
      communityId == null
      ? '#555555'
      : `hsl(${(communityId * 137.508) % 360} 70% 55%)`;
    } else if (colorMode === 'geo') {
      ctx.fillStyle = node.location === 'INT' ? '#ff4d4f' : '#1890ff';
    } else {
      ctx.fillStyle = node.type === 'project' ? '#52c41a' : '#1890ff';
    }

    ctx.fill();
    ctx.strokeStyle = '#ffffff';
    ctx.lineWidth = Math.max(0.5, 1.5 / globalScale);
    ctx.stroke();

    const labelAlpha = Math.max(
      0,
      Math.min(
        1,
        (globalScale - LABEL_FADE_START) /
        (LABEL_FADE_END - LABEL_FADE_START)
      )
    );
    if (label && labelAlpha > 0.01) {
      ctx.save();
      ctx.globalAlpha = labelAlpha;
      const fontSize = Math.max(4, 13 / globalScale);
      ctx.font = `bold ${fontSize}px sans-serif`;
      ctx.fillStyle = '#ffffff';
      ctx.textAlign = 'center';
      ctx.textBaseline = 'top';
      ctx.fillText(label, posX, posY + radius + 4 / globalScale);
      ctx.restore();
    }
  };

  return (
    <main className="graph-viewport" ref={viewportRef}>
    {viewportSize.w > 0 && viewportSize.h > 0 && (
      <ForceGraph2D<GraphNode, GraphLink>
      ref={graphRef}
      graphData={graphData}
      width={viewportSize.w}
      height={viewportSize.h}
      minZoom={minZoom}
      maxZoom={maxZoom}
      onZoom={onZoom}
      linkColor={
        linkColor ??
        ((link: GraphLink) => (link.isHidden ? '#ff4d4f' : '#ffffff'))
      }
      linkWidth={
        linkWidth ?? ((link: GraphLink) => (link.isHidden ? 2.5 : 1.5))
      }
      linkCurvature={(link: GraphLink) => (link.isHidden ? 0.3 : 0)}
      nodeCanvasObject={nodeCanvasObject ?? defaultNodeCanvasObject}
      onNodeClick={onNodeClick}
      onNodeRightClick={onNodeRightClick}
      onBackgroundClick={onBackgroundClick}
      onRenderFramePost={onRenderFramePost}
      linkDirectionalParticles={
        linkDirectionalParticles ?? (() => 0)
      }
      linkDirectionalParticleSpeed={0.007}
      />
    )}
    </main>
  );
}
