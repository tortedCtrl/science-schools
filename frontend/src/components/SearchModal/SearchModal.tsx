// src/components/SearchModal/SearchModal.tsx
import { useEffect } from 'react';
import type { SearchModalProps } from './SearchModal.types';
import { TopicExplorer } from '../TopicExplorer/TopicExplorer';

export function SearchModal({
    open,
    onClose,
    searchName,
    setSearchName,
    searchDepth,
    setSearchDepth,
    vCap,
    setVCap,
    showHiddenLinks,
    setShowHiddenLinks,
    colorMode,
    setColorMode,
    highlightCluster,
    setHighlightCluster,
    onApply,
    loading,
    algorithmMode,
    onTopicAuthorChoose,
}: SearchModalProps) {
    useEffect(() => {
        if (!open) return;
        const onKey = (e: KeyboardEvent) => {
            if (e.key === 'Escape') onClose();
        };
            window.addEventListener('keydown', onKey);
            return () => window.removeEventListener('keydown', onKey);
    }, [open, onClose]);

    if (!open) return null;

    const isLeiden = algorithmMode === 'leiden';

    return (
        <div className="modal-overlay" onMouseDown={onClose}>
        <div
        className="modal-content search-modal"
        onMouseDown={(e) => e.stopPropagation()}
        >
        <h2>Поиск и фильтры</h2>

        <div className="form-group">
        <label>Имя или ID объекта:</label>
        <input
        type="text"
        value={searchName}
        onChange={(e) => setSearchName(e.target.value)}
        placeholder="Например, Кузнецова…"
        autoFocus
        />
        </div>

        <div className="form-group">
        <label>Глубина поиска (слои): {searchDepth}</label>
        <input
        type="range"
        min={0}
        max={3}
        value={searchDepth}
        onChange={(e) => setSearchDepth(Number(e.target.value))}
        />
        </div>

        <div className="form-group">
        <label>Макс. вершин на экране:</label>
        <div className="vcap-row">
        <input
        type="range"
        min={1}
        max={128}
        value={vCap === '' ? 128 : vCap}
        onChange={(e) => setVCap(Number(e.target.value))}
        />
        <input
        type="number"
        className="vcap-number"
        min={1}
        value={vCap}
        onChange={(e) =>
            setVCap(e.target.value === '' ? '' : Number(e.target.value))
        }
        placeholder="∞"
        />
        </div>
        </div>

        <div className="modal-section">
        <h3>Дополнительные фильтры</h3>
        <TopicExplorer
        algorithm={algorithmMode}
        onAuthorChoose={onTopicAuthorChoose}
        />
        </div>

        {isLeiden && (
            <div className="modal-section">
            <h3>Отображение</h3>
            <div className="form-group checkbox">
            <label>
            <input
            type="checkbox"
            checked={showHiddenLinks}
            onChange={(e) => setShowHiddenLinks(e.target.checked)}
            />
            Подсветить скрытые связи за рубежом
            </label>
            </div>
            <div className="form-group">
            <label>Режим раскраски графа:</label>
            <div className="radio-group">
            <button
            type="button"
            className={`btn-toggle ${colorMode === 'type' ? 'active' : ''}`}
            onClick={() => setColorMode('type')}
            >
            Тип (Человек/Проект)
            </button>
            <button
            type="button"
            className={`btn-toggle ${colorMode === 'geo' ? 'active' : ''}`}
            onClick={() => setColorMode('geo')}
            >
            Гео-след (РФ / Зарубеж)
            </button>
            </div>
            </div>
            <div className="form-group checkbox">
            <label>
            <input
            type="checkbox"
            checked={highlightCluster}
            onChange={(e) => setHighlightCluster(e.target.checked)}
            />
            Раскрасить по кластерам (community_id)
            </label>
            </div>
            </div>
        )}

        <div className="modal-actions">
        <button type="button" className="btn-toggle" onClick={onClose}>
        Отмена
        </button>
        <button
        type="button"
        className="btn-submit"
        onClick={onApply}
        disabled={loading}
        >
        {loading ? 'Загрузка…' : 'Применить фильтры и найти'}
        </button>
        </div>
        </div>
        </div>
    );
}
