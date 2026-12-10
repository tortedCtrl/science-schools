// src/components/InfoPanel/InfoPanel.tsx
import type { InfoPanelProps } from './InfoPanel.types';

export function InfoPanel({
  selectedNode,
  rightOpen,
  onToggleRight,
  showCommunityTopics,
  communityTopics,
  communityTopicsLoading,
  communityTopicsError,
  onDownloadGraph,
  downloadDisabled,
  backToCommunitiesVisible,
  onBackToCommunities,
}: InfoPanelProps) {
  const isCommunity = selectedNode?.type === 'community';

  const iconDownload = (
    <svg viewBox="0 0 24 24" width="18" height="18" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round">
      <path d="M21 15v4a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-4" />
      <polyline points="7 10 12 15 17 10" />
      <line x1="12" y1="15" x2="12" y2="3" />
    </svg>
  );

  const iconBack = (
    <svg viewBox="0 0 24 24" width="18" height="18" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round">
      <line x1="19" y1="12" x2="5" y2="12" />
      <polyline points="12 19 5 12 12 5" />
    </svg>
  );

  return (
    <aside className={`sidebar info-panel ${rightOpen ? 'open' : 'closed'}`}>
      <button
        type="button"
        className="sidebar-handle"
        onClick={onToggleRight}
        title={rightOpen ? 'Свернуть информацию' : 'Развернуть информацию'}
        aria-label={rightOpen ? 'Свернуть информацию' : 'Развернуть информацию'}
      >
        <svg className="handle-icon" viewBox="0 0 24 24" width="20" height="20" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round">
          <circle cx="12" cy="12" r="9" />
          <line x1="12" y1="11" x2="12" y2="16" />
          <circle cx="12" cy="8" r="0.6" fill="currentColor" stroke="none" />
        </svg>
      </button>

      {/* Рейл при свёрнутой шторке: «Назад» над «Скачать». */}
      {!rightOpen && (
        <div className="rail-buttons" role="toolbar" aria-label="Быстрые действия">
          {backToCommunitiesVisible && (
            <button
              type="button"
              className="rail-btn"
              onClick={onBackToCommunities}
              title="Назад к сообществам"
              aria-label="Назад к сообществам"
            >
              {iconBack}
              <span className="rail-btn-label">Назад</span>
            </button>
          )}
          <button
            type="button"
            className="rail-btn"
            onClick={onDownloadGraph}
            disabled={downloadDisabled}
            title="Скачать JSON графа"
            aria-label="Скачать JSON графа"
          >
            {iconDownload}
            <span className="rail-btn-label">Скачать</span>
          </button>
        </div>
      )}

      <div className="sidebar-content">
        <div className="info-toolbar">
          {backToCommunitiesVisible && (
            <button
              type="button"
              className="icon-btn icon-btn--wide"
              onClick={onBackToCommunities}
              title="Назад к сообществам"
              aria-label="Назад к сообществам"
            >
              {iconBack}
              <span className="icon-btn-label">Назад к сообществам</span>
            </button>
          )}
          <button
            type="button"
            className="icon-btn"
            onClick={onDownloadGraph}
            disabled={downloadDisabled}
            title="Скачать JSON графа"
            aria-label="Скачать JSON графа"
          >
            {iconDownload}
          </button>
        </div>

        <h2>Информация</h2>
        {selectedNode ? (
          <div className="node-details">
            <h3>{selectedNode.name}</h3>
            <p><strong>ID:</strong> {selectedNode.id}</p>
            {isCommunity ? (
              <p><strong>Участников:</strong> {selectedNode.memberCount ?? '—'}</p>
            ) : (
              <>
                <p>
                  <strong>Регион публикаций:</strong>{' '}
                  {selectedNode.location === 'RU' ? '🇷🇺 Россия' : '🌐 Международный / Скрытый'}
                </p>
                <p>
                  <strong>Категория:</strong>{' '}
                  {selectedNode.type === 'project' ? 'Организация / Проект' : 'Ученый / Сотрудник'}
                </p>
              </>
            )}
            {selectedNode.info && (
              <>
                <hr />
                <p style={{ lineHeight: '1.5' }}>{selectedNode.info}</p>
              </>
            )}
            {isCommunity && (
              <p className="placeholder-text" style={{ marginTop: 12 }}>
                Двойной клик по сообществу откроет граф его авторов.
              </p>
            )}
          </div>
        ) : (
          <p className="placeholder-text">Кликните на объект, чтобы увидеть информацию о нём.</p>
        )}

        {showCommunityTopics && (
          <section className="community-topics">
            <hr />
            <h3>Популярные темы научной школы</h3>
            {communityTopicsLoading ? (
              <p className="placeholder-text">Загрузка тем...</p>
            ) : communityTopicsError ? (
              <p className="community-topics-error">{communityTopicsError}</p>
            ) : selectedNode?.community_id == null ? (
              <p className="placeholder-text">Выберите сообщество, чтобы посмотреть его темы.</p>
            ) : communityTopics.length ? (
              <ol className="community-topic-list">
                {communityTopics.map((topic, index) => (
                  <li key={topic.topic_id}>
                    <span className="community-topic-rank">{index + 1}.</span>
                    <span className="community-topic-name">{topic.name}</span>
                    <span className="community-topic-weight">{topic.weight.toFixed(3)}</span>
                  </li>
                ))}
              </ol>
            ) : (
              <p className="placeholder-text">Для этого сообщества темы не найдены.</p>
            )}
          </section>
        )}
      </div>
    </aside>
  );
}