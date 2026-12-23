// src/components/SummaryPanel/SummaryPanel.tsx
import { useCallback, useEffect, useRef, useState } from 'react';
import { useGenerateSummary } from '../../hooks/backend';
import { serializeGraphData } from '../../utils/graph';
import { MAX_DISPLAYED_NODES } from '../../constants';
import { TopicExplorer } from '../TopicExplorer/TopicExplorer';
import type { SummaryPanelProps } from './SummaryPanel.types';

const iconSearch = (
  <svg
    className="handle-icon"
    viewBox="0 0 24 24"
    width="20"
    height="20"
    fill="none"
    stroke="currentColor"
    strokeWidth="2"
    strokeLinecap="round"
    strokeLinejoin="round"
  >
    <circle cx="11" cy="11" r="7" />
    <line x1="21" y1="21" x2="16.65" y2="16.65" />
  </svg>
);

const iconDocument = (
  <svg
    className="handle-icon"
    viewBox="0 0 24 24"
    width="20"
    height="20"
    fill="none"
    stroke="currentColor"
    strokeWidth="2"
    strokeLinecap="round"
    strokeLinejoin="round"
  >
    <path d="M14 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V8z" />
    <polyline points="14 2 14 8 20 8" />
    <line x1="8" y1="13" x2="16" y2="13" />
    <line x1="8" y1="17" x2="16" y2="17" />
  </svg>
);

export function SummaryPanel({
  open,
  algorithm,
  graphData,
  memberships,
  activeTab,
  onSelectTab,
  searchName,
  setSearchName,
  searchDepth,
  setSearchDepth,
  vCap,
  setVCap,
  onApply,
  loading,
  onTopicAuthorChoose,
  semanticSearch,
}: SummaryPanelProps) {
  const generateSummary = useGenerateSummary();
  const [summary, setSummary] = useState('');
  const [summaryLoading, setSummaryLoading] = useState(false);
  const [summaryError, setSummaryError] = useState<string | null>(null);
  const requestIdRef = useRef(0);

  useEffect(
    () => () => {
      requestIdRef.current += 1;
    },
    []
  );

  const requestSummary = useCallback(async () => {
    const requestId = ++requestIdRef.current;
    setSummary('');
    setSummaryError(null);
    setSummaryLoading(true);
    try {
      const result = await generateSummary(
        serializeGraphData(graphData, algorithm, memberships)
      );
      if (requestId === requestIdRef.current) {
        setSummary(result);
      }
    } catch (error) {
      console.error('Graph summary API error:', error);
      if (requestId === requestIdRef.current) {
        setSummaryError(
          'Не удалось получить сводку. Проверьте соединение с сервером и повторите попытку.'
        );
      }
    } finally {
      if (requestId === requestIdRef.current) {
        setSummaryLoading(false);
      }
    }
  }, [generateSummary, graphData, algorithm, memberships]);

  useEffect(() => {
    if (!open || activeTab !== 'summary' || algorithm === 'graphchi') return;
    requestSummary();
  }, [open, activeTab, algorithm, requestSummary]);

  return (
    <aside className={`sidebar summary-panel ${open ? 'open' : 'closed'}`}>
      <button
        type="button"
        className={`sidebar-handle sidebar-handle--filters ${
          open && activeTab === 'filters' ? 'active' : ''
        }`}
        onClick={() => onSelectTab('filters')}
        title={
          open && activeTab === 'filters'
            ? 'Свернуть панель'
            : 'Поиск и фильтры'
        }
        aria-label={
          open && activeTab === 'filters'
            ? 'Свернуть панель'
            : 'Поиск и фильтры'
        }
        aria-pressed={open && activeTab === 'filters'}
      >
        {iconSearch}
      </button>
      <button
        type="button"
        className={`sidebar-handle sidebar-handle--summary ${
          open && activeTab === 'summary' ? 'active' : ''
        }`}
        onClick={() => onSelectTab('summary')}
        title={
          open && activeTab === 'summary'
            ? 'Свернуть панель'
            : 'Сводка ИИ'
        }
        aria-label={
          open && activeTab === 'summary' ? 'Свернуть панель' : 'Сводка ИИ'
        }
        aria-pressed={open && activeTab === 'summary'}
      >
        {iconDocument}
      </button>

      <div className="sidebar-content summary-content">
        <div className="filters-section" hidden={activeTab !== 'filters'}>
          <h2>Поиск и фильтры</h2>
          {semanticSearch}
        </div>
        {activeTab === 'filters' && (
          <div className="filters-section">

            <div className="form-group">
              <label>Имя или ID объекта:</label>
              <input
                type="text"
                value={searchName}
                onChange={(e) => setSearchName(e.target.value)}
                placeholder="Например, Кузнецова…"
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
              <label>
                Макс. вершин на экране: {vCap}
              </label>
              <input
                type="range"
                min={1}
                max={MAX_DISPLAYED_NODES}
                value={vCap}
                onChange={(e) => setVCap(Number(e.target.value))}
              />
            </div>

            <div className="panel-section">
              <h3>Дополнительные фильтры</h3>
              <TopicExplorer
                algorithm={algorithm}
                onAuthorChoose={onTopicAuthorChoose}
              />
            </div>

            <div className="panel-actions">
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
        )}

        {activeTab === 'summary' && (
          <div className="summary-section">
            <h2>Сводка ИИ</h2>
            <textarea
              className="summary-output"
              value={
                summaryLoading ? 'Формирую сводку…' : summaryError ?? summary
              }
              placeholder={
                algorithm === 'graphchi'
                  ? 'ИИ-сводка для GraphChi пока не поддерживается.'
                  : 'Здесь появится сводка по текущему графу.'
              }
              readOnly
              aria-label="Текст сводки"
              aria-live="polite"
            />
            <button
              type="button"
              className="summary-button"
              onClick={requestSummary}
              disabled={summaryLoading || algorithm === 'graphchi'}
            >
              {algorithm === 'graphchi'
                ? 'Сводка для GraphChi недоступна'
                : summaryLoading
                  ? 'Формирую сводку…'
                  : 'Сгенерировать ещё раз'}
            </button>
          </div>
        )}
      </div>
    </aside>
  );
}