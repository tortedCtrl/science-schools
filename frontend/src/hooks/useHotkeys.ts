// src/hooks/useHotkeys.ts
import { useEffect } from 'react';
import type { AlgorithmMode } from '../types';

export interface UseHotkeysParams {
  algorithmMode: AlgorithmMode;
  highlightedNodeIds: ReadonlySet<string>;
  drilldownActive: boolean;
  drilldownCommunityIds: number[] | null;
  fullGraphDataNodeCount: number;

  visibleCommunityIds: string[];

  switchAlgorithmMode: (mode: AlgorithmMode) => void;
  backToCommunities: () => void;
  onEnterDrilldown: (ids: number[]) => void;
  onEscape: () => void;
  selectAllCommunities: (ids: string[]) => void;
  clearSelection: () => void;
  onDownload: () => void;

  toggleLeftTab: (tab: 'filters' | 'summary') => void;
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
    visibleCommunityIds,
    switchAlgorithmMode,
    backToCommunities,
    onEnterDrilldown,
    onEscape,
    selectAllCommunities,
    clearSelection,
    onDownload,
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

      // Esc работает всегда.
      if (e.key === 'Escape') {
        onEscape();
        return;
      }

      if (editing) return;

      // a / A — выделить все сообщества (только BigCLAM).
      // Shift+A — снять выделение (выбрать «ничего»).
      if (e.key === 'a' || e.key === 'A' || e.code === 'KeyA') {
        e.preventDefault();
        if (e.shiftKey) {
          clearSelection();
        } else if (algorithmMode === 'bigclam') {
          selectAllCommunities(visibleCommunityIds);
        }
        return;
      }

      // Tab — переключить алгоритм.
      if (e.key === 'Tab') {
        e.preventDefault();
        const nextMode: Record<AlgorithmMode, AlgorithmMode> = {
          leiden: 'bigclam',
          bigclam: 'graphchi',
          graphchi: 'leiden',
        };
        switchAlgorithmMode(nextMode[algorithmMode]);
        return;
      }

      // + / - / 0 — зум.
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

      // Enter — дриллдаун по выделенным.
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

      // Backspace — назад к сообществам.
      if (e.key === 'Backspace') {
        if (drilldownActive || (drilldownCommunityIds?.length ?? 0) > 0) {
          e.preventDefault();
          backToCommunities();
        }
        return;
      }

      // Shift+S — скачать JSON.
      if (
        (e.key === 's' || e.key === 'S' || e.code === 'KeyS') &&
        e.shiftKey
      ) {
        e.preventDefault();
        onDownload();
        return;
      }

      // f / 1 — toggle поиска (левая панель, вкладка «Фильтры»).
      if (
        e.key === 'f' ||
        e.key === 'F' ||
        e.code === 'KeyF' ||
        e.key === '1' ||
        e.code === 'Digit1' ||
        e.code === 'Numpad1'
      ) {
        e.preventDefault();
        toggleLeftTab('filters');
        return;
      }

      // 2 / i — toggle правой шторки.
      if (
        e.key === '2' ||
        e.code === 'Digit2' ||
        e.code === 'Numpad2' ||
        e.key === 'i' ||
        e.key === 'I' ||
        e.code === 'KeyI'
      ) {
        e.preventDefault();
        toggleRightPanel();
        return;
      }

      // 3 / r — toggle сводки ИИ.
      if (
        e.key === '3' ||
        e.code === 'Digit3' ||
        e.code === 'Numpad3' ||
        e.key === 'r' ||
        e.key === 'R' ||
        e.code === 'KeyR'
      ) {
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
    visibleCommunityIds,
    switchAlgorithmMode,
    backToCommunities,
    onEnterDrilldown,
    onEscape,
    selectAllCommunities,
    clearSelection,
    onDownload,
    toggleLeftTab,
    toggleRightPanel,
    zoomIn,
    zoomOut,
    zoomReset,
  ]);
}