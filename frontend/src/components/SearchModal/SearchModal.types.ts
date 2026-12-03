// src/components/SearchModal/SearchModal.types.ts
import type { ColorMode } from '../../types';

export interface SearchModalProps {
    open: boolean;
    onClose: () => void;
    // Значения
    searchName: string;
    setSearchName: (v: string) => void;
    searchDepth: number;
    setSearchDepth: (v: number) => void;
    vCap: number | '';
    setVCap: (v: number | '') => void;
    showHiddenLinks: boolean;
    setShowHiddenLinks: (v: boolean) => void;
    colorMode: ColorMode;
    setColorMode: (v: ColorMode) => void;
    highlightCluster: boolean;
    setHighlightCluster: (v: boolean) => void;
    // Действие
    onApply: () => void;
    loading: boolean;
    // Режим, для которого актуальны настройки
    algorithmMode: 'leiden' | 'bigclam';
    onTopicAuthorChoose: (authorId: number) => void;
}
