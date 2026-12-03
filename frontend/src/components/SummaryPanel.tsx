import { useEffect, useRef, useState } from 'react';
import type { AlgorithmMode, GraphData } from '../types';
import { useGenerateSummary } from '../hooks/backend';
import { serializeGraphData } from '../utils/graph';

interface SummaryPanelProps {
    open: boolean;
    onToggle: () => void;
    algorithm: AlgorithmMode;
    graphData: GraphData;
    memberships: ReadonlyMap<string, number[]>;
}

export function SummaryPanel({
    open,
    onToggle,
    algorithm,
    graphData,
    memberships,
}: SummaryPanelProps) {
    const generateSummary = useGenerateSummary();
    const [summary, setSummary] = useState('');
    const [loading, setLoading] = useState(false);
    const requestIdRef = useRef(0);

    useEffect(() => () => {
        requestIdRef.current += 1;
    }, []);

    const requestSummary = async () => {
        const requestId = ++requestIdRef.current;
        setSummary('');
        setLoading(true);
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
                setSummary(
                    'Не удалось получить сводку. Проверьте соединение с сервером и повторите попытку.'
                );
            }
        } finally {
            if (requestId === requestIdRef.current) {
                setLoading(false);
            }
        }
    };

    return (
        <aside className={`sidebar summary-panel ${open ? 'open' : 'closed'}`}>
            <button
                type="button"
                className="sidebar-handle"
                onClick={onToggle}
                title={open ? 'Свернуть сводку' : 'Развернуть сводку'}
                aria-label={open ? 'Свернуть сводку' : 'Развернуть сводку'}
            >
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
            </button>

            <div className="sidebar-content summary-content">
                <div className="summary-header">
                    <h2>Сводка</h2>
                </div>
                <textarea
                    className="summary-output"
                    value={summary}
                    placeholder="Здесь появится сводка по текущему графу."
                    readOnly
                    aria-label="Текст сводки"
                    aria-live="polite"
                />
                <button
                    type="button"
                    className="summary-button"
                    onClick={requestSummary}
                    disabled={loading}
                >
                    {loading ? 'Формирую сводку…' : 'Отобразить сводку'}
                </button>
            </div>
        </aside>
    );
}
