// src/components/GraphView/GraphView.types.ts
import type { RefObject } from 'react';
import type {
  ForceGraphMethods,
  LinkObject,
  NodeObject,
} from 'react-force-graph-2d';
import type { ColorMode, GraphData, GraphLink, GraphNode } from '../../types';

export type ForceGraphHandle = ForceGraphMethods<
  NodeObject<GraphNode>,
  LinkObject<GraphNode, GraphLink>
>;

export interface GraphViewProps {
  graphData: GraphData;
  viewportSize: { w: number; h: number };
  viewportRef: RefObject<HTMLDivElement>;

  colorMode: ColorMode;
  highlightCluster: boolean;
  onNodeClick: (node: GraphNode) => void;
  onNodeRightClick?: (node: GraphNode, event: MouseEvent) => void;
  onBackgroundClick?: () => void;
  graphRef?: RefObject<ForceGraphHandle | undefined>;
  nodeCanvasObject?: (
    node: GraphNode,
    ctx: CanvasRenderingContext2D,
    globalScale: number
  ) => void;
  onRenderFramePost?: (
    ctx: CanvasRenderingContext2D,
    globalScale: number
  ) => void;
  linkColor?: (link: GraphLink) => string;
  linkWidth?: (link: GraphLink) => number;
  linkDirectionalParticles?: (link: GraphLink) => number;

  minZoom?: number;
  maxZoom?: number;
  onZoom?: (transform: { k: number; x: number; y: number }) => void;
}
