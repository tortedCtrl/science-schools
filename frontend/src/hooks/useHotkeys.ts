// src/hooks/useHotkeys.ts
import { useEffect } from 'react';

export interface UseHotkeysParams {
  algorithmMode: 'leiden' | 'bigclam';
  highlightedNodeIds: ReadonlySet<string>;
  drilldownActive: boolean;
  drilldownCommunityIds: number[] | null;
  fullGraphDataNodeCount: number;

  switchAlgorithmMode: (mode: 'leiden' | 'bigclam') => void;
  backToCommunities: () => void;
  onEnterDrilldown: (ids: number[]) => void;
  onEscape: () => void;

  // toggle вкладки левой панели: 'filters' | 'summary'
  toggleLeftTab: (tab: 'filters' | 'summary') => void;
  // toggle правой панели
  toggleRightPanel: () => void;

  zoomIn: () => void;
  zoomOut: () => void;
  zoomReset: () => void;
}

export function useHotkeys(params: UseHotkeysParams) {
  const {
    algorithmMode,
    highlightedNodeIds,
    drilldownActive,
    drilldownCommunityIds,
    fullGraphDataNodeCount,
    switchAlgorithmMode,
    backToCommunities,
    onEnterDrilldown,
    onEscape,
    toggleLeftTab,
    toggleRightPanel,
    zoomIn,
    zoomOut,
    zoomReset,
  } = params;

  useEffect(() => {
    const isEditable = (el: Element | null): boolean => {
      if (!el) return false;
      const tag = el.tagName;
      return tag === 'INPUT' || tag === 'TEXTAREA' || tag === 'SELECT';
    };

    const handler = (e: KeyboardEvent) => {
      const target = e.target as Element | null;
      const editing =
        isEditable(target) || isEditable(document.activeElement);

      if (e.key === 'Escape') {
        onEscape();
        return;
      }

      if (editing) return;

      if (e.key === 'Tab') {
        e.preventDefault();
        switchAlgorithmMode(
          algorithmMode === 'bigclam' ? 'leiden' : 'bigclam'
        );
        return;
      }

      if (e.key === '+' || e.key === '=') {
        e.preventDefault();
        zoomIn();
        return;
      }
      if (e.key === '-' || e.key === '_') {
        e.preventDefault();
        zoomOut();
        return;
      }
      if (e.key === '0') {
        e.preventDefault();
        zoomReset();
        return;
      }

      if (e.key === 'Enter') {
        if (algorithmMode !== 'bigclam') return;
        const ids: number[] = [];
        for (const id of highlightedNodeIds) {
          if (String(id).startsWith('community-')) {
            const cid = Number(String(id).replace('community-', ''));
            if (Number.isFinite(cid)) ids.push(cid);
          }
        }
        if (ids.length === 0) return;
        e.preventDefault();
        onEnterDrilldown(ids);
        return;
      }

      if (e.key === 'Backspace') {
        if (drilldownActive || (drilldownCommunityIds?.length ?? 0) > 0) {
          e.preventDefault();
          backToCommunities();
        }
        return;
      }

      // 1 / s — toggle поиска (левая панель, вкладка «Фильтры»).
      if (e.key === '1' || e.key === 's' || e.key === 'S') {
        e.preventDefault();
        toggleLeftTab('filters');
        return;
      }

      // 2 / i — toggle правой шторки.
      if (e.key === '2' || e.key === 'i' || e.key === 'I') {
        e.preventDefault();
        toggleRightPanel();
        return;
      }

      // 3 / r — toggle сводки ИИ (левая панель, вкладка «Сводка ИИ»).
      if (e.key === '3' || e.key === 'r' || e.key === 'R') {
        e.preventDefault();
        toggleLeftTab('summary');
        return;
      }

      void fullGraphDataNodeCount;
    };

    window.addEventListener('keydown', handler);
    return () => window.removeEventListener('keydown', handler);
  }, [
    algorithmMode,
    highlightedNodeIds,
    drilldownActive,
    drilldownCommunityIds,
    fullGraphDataNodeCount,
    switchAlgorithmMode,
    backToCommunities,
    onEnterDrilldown,
    onEscape,
    toggleLeftTab,
    toggleRightPanel,
    zoomIn,
    zoomOut,
    zoomReset,
  ]);
}