// src/components/InfoPanel/InfoPanel.types.ts
import type { CommunityTopic } from '../../hooks/backend';
import type { GraphNode } from '../../types';

export type InfoPanelNode = GraphNode;

export interface InfoPanelProps {
    selectedNode: InfoPanelNode | null;
    rightOpen: boolean;
    onToggleRight: () => void;
    showCommunityTopics: boolean;
    communityTopics: CommunityTopic[];
    communityTopicsLoading: boolean;
    communityTopicsError: string | null;
    onOpenFilters: () => void;
    onDownloadGraph: () => void;
    downloadDisabled?: boolean;
    backToCommunitiesVisible: boolean;
    onBackToCommunities: () => void;
}
