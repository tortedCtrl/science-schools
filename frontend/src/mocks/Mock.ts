// src/mocks/graphMock.ts
//
// Мок-данные для фронтовой отладки без бэкенда.
// Включается/выключается флагом USE_MOCK_GRAPH в этом файле.
// Полностью удаляется: убрать импорт в App.tsx и удалить этот файл.

import type { GraphData, GraphNode, GraphLink } from '../types';

export const USE_MOCK_GRAPH = true; // ← переключатель

// ---------- Leiden (авторы) ----------

const RU_NAMES = [
    'Кузнецова', 'Иванов', 'Петров', 'Смирнова', 'Соколов',
'Попова', 'Лебедев', 'Козлов', 'Новикова', 'Морозов',
];
const INT_NAMES = [
    'Smith', 'Johnson', 'Williams', 'Brown', 'Jones',
'Garcia', 'Miller', 'Davis', 'Rodriguez', 'Martinez',
];

function makeLeidenMock(count = 90): GraphData {
    const nodes: GraphNode[] = [];
    const links: GraphLink[] = [];

    for (let i = 0; i < count; i++) {
        const isRu = i % 2 === 0;
        const pool = isRu ? RU_NAMES : INT_NAMES;
        const name = `${pool[i % pool.length]} ${Math.floor(i / pool.length) + 1}`;
        nodes.push({
            id: `author-${i}`,
            name,
            community_id: i % 7,
            location: isRu ? 'RU' : 'INT',
            type: i % 11 === 0 ? 'project' : 'person',
            info: `Мок-профиль автора #${i}. Публикации, аффилиации, скрытые связи.`,
        });
    }

    // Случайные связи (детерминированно, без Math.random — чтобы мок был стабильным).
    for (let i = 0; i < count; i++) {
        const deg = 2 + (i % 4);
        for (let k = 0; k < deg; k++) {
            const j = (i * 7 + k * 13 + 3) % count;
            if (j === i) continue;
            const source = `author-${i}`;
            const target = `author-${j}`;
            if (links.some((l) => l.source === source && l.target === target)) continue;
            links.push({
                source,
                target,
                isHidden: (i + k) % 9 === 0,
            });
        }
    }

    return { nodes, links };
}

// ---------- BigCLAM (сообщества) ----------

export type BigClamMockResult = {
    nodes: GraphNode[];
    links: GraphLink[];
    memberships: Map<string, number[]>;
};

function makeBigClamMock(communityCount = 12, authorsPerCommunity = 8): BigClamMockResult {
    const nodes: GraphNode[] = [];
    const links: GraphLink[] = [];
    const memberships = new Map<string, number[]>();

    // Вершины-сообщества
    for (let c = 0; c < communityCount; c++) {
        const memberCount = authorsPerCommunity + (c % 5) * 3;
        nodes.push({
            id: `community-${c}`,
            name: `Сообщество ${c}`,
            community_id: c,
            type: 'community',
            memberCount,
            info: `Мок-описание сообщества #${c}. Научная школа, тематика, участники.`,
        });
    }

    // Авторы + членства + связи автор↔сообщество
    let authorIdx = 0;
    for (let c = 0; c < communityCount; c++) {
        const count = authorsPerCommunity + (c % 5) * 3;
        for (let k = 0; k < count; k++) {
            const id = `author-${authorIdx++}`;
            const isRu = authorIdx % 2 === 0;
            const name = isRu
            ? `${RU_NAMES[authorIdx % RU_NAMES.length]} ${authorIdx}`
            : `${INT_NAMES[authorIdx % INT_NAMES.length]} ${authorIdx}`;
            nodes.push({
                id,
                name,
                community_id: c,
                location: isRu ? 'RU' : 'INT',
                type: authorIdx % 11 === 0 ? 'project' : 'person',
                info: `Мок-профиль автора ${id}.`,
            });
            memberships.set(id, [c]);
            links.push({
                source: `community-${c}`,
                target: id,
                isInvisible: true,
            });
        }
    }

    // Немного межсообщественных связей авторов
    const authorIds = Array.from(memberships.keys());
    for (let i = 0; i < authorIds.length; i += 3) {
        const j = (i * 5 + 11) % authorIds.length;
        if (i === j) continue;
        links.push({
            source: authorIds[i],
            target: authorIds[j],
            isHidden: i % 4 === 0,
        });
    }

    return { nodes, links, memberships };
}

// ---------- Публичные геттеры для App ----------

export async function fetchMockLeiden(): Promise<GraphData> {
    // имитация сети
    await new Promise((r) => setTimeout(r, 200));
    return makeLeidenMock(90);
}

export async function fetchMockBigClam(): Promise<BigClamMockResult> {
    await new Promise((r) => setTimeout(r, 200));
    return makeBigClamMock(12, 8);
}

// ---------- Мок тем сообщества ----------

import type { CommunityTopic } from '../hooks/backend';

export async function fetchMockCommunityTopics(
    _algorithm: string,
    communityId: number | null
): Promise<CommunityTopic[]> {
    await new Promise((r) => setTimeout(r, 150));
    if (communityId == null) return [];
    return [
        { topic_id: `t-${communityId}-1`, name: 'Машинное обучение', weight: 0.912, article_count: 42 },
        { topic_id: `t-${communityId}-2`, name: 'Квантовые вычисления', weight: 0.734, article_count: 31 },
        { topic_id: `t-${communityId}-3`, name: 'Биоинформатика', weight: 0.521, article_count: 18 },
    ];
}
