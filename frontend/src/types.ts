// src/types.ts
export type AlgorithmMode = 'leiden' | 'bigclam';
export type ColorMode = 'type' | 'geo';

export type GraphNode = {
    id: string;
    name?: string;
    community_id?: number | null;
    location?: string;
    type?: string;
    info?: string;
    memberCount?: number;
    [key: string]: any;
};

export type GraphLink = {
    source: string | GraphNode;
    target: string | GraphNode;
    isHidden?: boolean;
    [key: string]: any;
};

export type GraphData = {
    nodes: GraphNode[];
    links: GraphLink[];
};
