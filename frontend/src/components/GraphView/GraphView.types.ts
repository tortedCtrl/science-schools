// src/components/GraphView/GraphView.types.ts
import type { RefObject } from 'react';
import type { ColorMode } from '../../types';

export type ForceGraphHandle = {
  d3Force: (name: string, force?: any) => any;
  d3ReheatSimulation: () => void;
  zoom: (scale?: number, duration?: number) => void;
  graphData: () => { nodes: any[]; links: any[] };
  screen2GraphCoords: (x: number, y: number) => { x: number; y: number };
  graph2ScreenCoords: (x: number, y: number) => { x: number; y: number };
  [key: string]: any;
};

export interface GraphViewProps {
  graphData: { nodes: any[]; links: any[] };
  viewportSize: { w: number; h: number };
  viewportRef: RefObject<HTMLDivElement>;

  // Необязательны: App передаёт свой nodeCanvasObject, поэтому дефолтная
  // раскраска (colorMode/highlightCluster) не используется.
  colorMode?: ColorMode;
  highlightCluster?: boolean;

  onNodeClick: (node: any, event: MouseEvent) => void;
  onNodeRightClick?: (node: any, event: MouseEvent) => void;
  onBackgroundClick?: () => void;
  graphRef?: RefObject<any>;
  nodeCanvasObject?: (
    node: any,
    ctx: CanvasRenderingContext2D,
    globalScale: number
  ) => void;
  onRenderFramePost?: (
    ctx: CanvasRenderingContext2D,
    globalScale: number
  ) => void;
  linkColor?: (link: any) => string;
  linkWidth?: (link: any) => number;
  linkDirectionalParticles?: (link: any) => number;
  linkCurvature?: (link: any) => number;

  minZoom?: number;
  maxZoom?: number;
  onZoom?: (transform: { k: number; x: number; y: number }) => void;
}