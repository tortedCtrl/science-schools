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

const iconSearchSmall = (
  <svg
    className="graph-search-icon"
    viewBox="0 0 24 24"
    width="16"
    height="16"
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
}: SummaryPanelProps) {
  const generateSummary = useGenerateSummary();
  const [summary, setSummary] = useState('');
  const [summaryLoading, setSummaryLoading] = useState(false);
  const [summaryError, setSummaryError] = useState<string | null>(null);
  const requestIdRef = useRef(0);

  // Шторка «Поиск в отображаемом графе»: по умолчанию свёрнута.
  const [graphSearchOpen, setGraphSearchOpen] = useState(false);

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
        {activeTab === 'filters' && (
          <div className="filters-section">
            <h2>Поиск и фильтры</h2>

            {/* Макс. вершин — всегда видим, над поиском в графе */}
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

            {/* Сворачиваемая шторка «Поиск в отображаемом графе» */}
            <div className={`graph-search-drawer ${graphSearchOpen ? 'open' : ''}`}>
              <button
                type="button"
                className="graph-search-drawer-toggle"
                onClick={() => setGraphSearchOpen((v) => !v)}
                aria-expanded={graphSearchOpen}
                aria-controls="graph-search-drawer-body"
              >
                <span className="graph-search-drawer-arrow" aria-hidden="true">
                  {graphSearchOpen ? '▾' : '▸'}
                </span>
                <span>Поиск в отображаемом графе</span>
              </button>

              {graphSearchOpen && (
                <div
                  className="graph-search-drawer-body"
                  id="graph-search-drawer-body"
                >
                  <div className="form-group">
                    <label htmlFor="graph-search-name">Имя или ID объекта:</label>
                    <div className="graph-search-input-row">
                      <input
                        id="graph-search-name"
                        type="text"
                        value={searchName}
                        onChange={(e) => setSearchName(e.target.value)}
                        placeholder="Например, Кузнецова…"
                        onKeyDown={(e) => {
                          if (e.key === 'Enter' && !loading) {
                            e.preventDefault();
                            onApply();
                          }
                        }}
                      />
                      <button
                        type="button"
                        className="graph-search-go"
                        onClick={onApply}
                        disabled={loading}
                        title={loading ? 'Загрузка…' : 'Найти в графе'}
                        aria-label={loading ? 'Загрузка…' : 'Найти в графе'}
                      >
                        {iconSearchSmall}
                      </button>
                    </div>
                  </div>

                  <div className="form-group">
                    <label>
                      Глубина поиска (слои): {searchDepth}
                    </label>
                    <input
                      type="range"
                      min={0}
                      max={3}
                      value={searchDepth}
                      onChange={(e) => setSearchDepth(Number(e.target.value))}
                    />
                  </div>
                </div>
              )}
            </div>

            {/* TopicExplorer без обёртки .panel-section — одна разделительная линия
                остаётся только у .topic-explorer (border-top). */}
            <TopicExplorer
              algorithm={algorithm}
              onAuthorChoose={onTopicAuthorChoose}
            />

            {/* Кнопка применения доп. фильтров — всегда видна, вне шторки. */}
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