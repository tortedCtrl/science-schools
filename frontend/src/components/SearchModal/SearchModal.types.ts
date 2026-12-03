// src/components/SearchModal/SearchModal.types.ts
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
    // Действие
    onApply: () => void;
    loading: boolean;
    // Режим, для которого актуальны настройки
    algorithmMode: 'leiden' | 'bigclam';
    onTopicAuthorChoose: (authorId: number) => void;
}
