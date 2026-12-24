// src/types.ts
export type AlgorithmMode = 'leiden' | 'bigclam' | 'graphchi';
export type ColorMode = 'type' | 'geo';

export type GraphNode = {
    id: string;
    name?: string;
    community_id?: number | null;
    location?: 'RU' | 'INT';
    type?: string;
    info?: string;
    memberCount?: number;
    parentCommunityId?: number;
    originalNodeId?: string;
    isCommunity?: boolean;
    isAnchor?: boolean;
    weighted_degree?: number;
    val?: number;
    x?: number;
    y?: number;
    vx?: number;
    vy?: number;
    fx?: number;
    fy?: number;
};

export type GraphLink = {
    source: string | GraphNode;
    target: string | GraphNode;
    isHidden?: boolean;
    isInvisible?: boolean;
    weight?: number;
};

export type GraphData = {
    nodes: GraphNode[];
    links: GraphLink[];
};
