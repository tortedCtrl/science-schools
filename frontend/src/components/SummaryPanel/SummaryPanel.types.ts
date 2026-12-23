import type { ReactNode } from 'react';
// src/components/SummaryPanel/SummaryPanel.types.ts
import type { AlgorithmMode, GraphData } from '../../types';

export type LeftTab = 'filters' | 'summary';

export interface SummaryPanelProps {
  open: boolean;
  algorithm: AlgorithmMode;
  graphData: GraphData;
  memberships: ReadonlyMap<string, number[]>;

  activeTab: LeftTab;
  onSelectTab: (tab: LeftTab) => void;

  // Фильтры
  searchName: string;
  setSearchName: (v: string) => void;
  searchDepth: number;
  setSearchDepth: (v: number) => void;
  vCap: number;
  setVCap: (v: number) => void;
  onApply: () => void;
  loading: boolean;
  semanticSearch: ReactNode;
  onTopicAuthorChoose: (authorId: number) => void;
}