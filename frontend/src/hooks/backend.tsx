// src/hooks/backend.tsx
import { useCallback } from 'react';

import { api } from '../api';
import { MAX_DISPLAYED_NODES } from '../constants';
import type { AlgorithmMode } from '../types';
import type { SerializableGraph } from '../utils/graph';

export type CommunityTopic = {
    topic_id: string;
    name: string;
    weight: number;
    article_count: number;
};

export type SummaryResponse = {
    summary: string;
};

export type ApiGraphNode = {
    id: string;
    name: string;
    community_id: number | null;
    communities: { community_id: number }[];
    institution_name: string | null;
    weighted_degree: number;
};

export type ApiGraphLink = {
    source: string;
    target: string;
    weight: number;
};

export type ApiGraphResponse = {
    algorithm: AlgorithmMode;
    nodes: ApiGraphNode[] | null;
    links: ApiGraphLink[] | null;
};

export type GraphNode = {
    id: string;
    name: string;
    community_id: number | null;
    type: 'person';
    location: 'RU' | 'INT';
    info?: string;
    weighted_degree: number;
    val: number;
};

export type GraphLink = {
    source: string;
    target: string;
    weight?: number;
    isHidden: boolean;
};

export type GraphResponse = {
    nodes: GraphNode[];
    links: GraphLink[];
    memberships: Map<string, number[]>;
};

const DEFAULT_MAX_AUTHORS = MAX_DISPLAYED_NODES;

export function useGraph(
    algorithm: AlgorithmMode,
    maxAuthors: number = DEFAULT_MAX_AUTHORS
): () => Promise<GraphResponse> {
    return useCallback(async (): Promise<GraphResponse> => {
        const res = await api.get<ApiGraphResponse | null>('/graph', {
            params: { algorithm, max_authors: maxAuthors },
        });
        const data = res.data;
        if (!data || !Array.isArray(data.nodes) || !Array.isArray(data.links)) {
            return { nodes: [], links: [], memberships: new Map() };
        }

        const memberships = new Map<string, number[]>();
        const nodes = data.nodes
            .filter(
                (node): node is ApiGraphNode =>
                    !!node &&
                    typeof node.id === 'string'
            )
            .map((node): GraphNode => {
                const id = node.id;
                const communityIds = node.communities
                    .map((community) => community.community_id)
                    .filter(Number.isInteger);
                if (communityIds.length === 0 && node.community_id !== null) {
                    communityIds.push(node.community_id);
                }
                if (communityIds.length > 0) {
                    memberships.set(id, [...new Set(communityIds)]);
                }
                return {
                    id,
                    name: node.name,
                    community_id: communityIds[0] ?? null,
                    type: 'person' as const,
                    location: (node.institution_name ? 'RU' : 'INT') as 'RU' | 'INT',
                    info: node.institution_name ?? undefined,
                    weighted_degree: node.weighted_degree,
                    val: 1,
                };
            });

        const links: GraphLink[] = data.links
            .filter(
                (link): link is ApiGraphLink =>
                    !!link &&
                    typeof link.source === 'string' &&
                    typeof link.target === 'string'
            )
            .map((link) => ({
                source: link.source,
                target: link.target,
                weight: link.weight,
                isHidden: false,
            }));
        return { nodes, links, memberships };
    }, [algorithm, maxAuthors]);
}

export function useCommunityTopics(
    algorithm: AlgorithmMode,
    communityId: number | null
): () => Promise<CommunityTopic[]> {
    return useCallback(async () => {
        if (communityId == null) return [];
        const response = await api.get<CommunityTopic[]>(
            `/communities/${algorithm}/${communityId}/topics`
        );
        return response.data;
    }, [algorithm, communityId]);
}

export async function fetchNeighborhood(
    algorithm: AlgorithmMode,
    authorId: number,
    depth: number,
    cap: number
): Promise<GraphResponse> {

    const response = await api.get<ApiGraphResponse>(
        '/graph/neighborhood',
        {
            params: {
                algorithm: algorithm,
                author_id: authorId,
                depth: depth,
                v_cap: cap,
            },
        }
    );

    const data = response.data;

    if (!data ||
        !Array.isArray(data.nodes) ||
        !Array.isArray(data.links)) {
        throw new Error('Некорректный ответ сервера');
    }
    const memberships = new Map<string, number[]>();

    const nodes: GraphNode[] = data.nodes.map((node) => {
        const id = String(node.id);

        const communityIds = (node.communities ?? [])
            .map((community) => community.community_id)
            .filter(Number.isInteger);

        if (
            communityIds.length === 0 &&
            node.community_id != null
        ) {
            communityIds.push(node.community_id);
        }

        memberships.set(id, [...new Set(communityIds)]);

        return {
            id,
            name: node.name,
            community_id: communityIds[0] ?? null,
            type: 'person',
            location: node.institution_name ? 'RU' : 'INT',
            info: node.institution_name ?? undefined,
            weighted_degree: node.weighted_degree,
            val: 1,
        };
    });

    const links: GraphLink[] = data.links.map((link) => ({
        source: String(link.source),
        target: String(link.target),
        weight: link.weight,
        isHidden: false,
    }));

    return { nodes, links, memberships };
}

export type AuthorSearchResult = {
    id: number;
    name: string;
    openalex_id: string;
    institution_name: string | null;
};

export async function searchAuthors(
    query: string
): Promise<AuthorSearchResult[]> {

    const response = await api.get<AuthorSearchResult[]>(
        '/authors/search',
        {
            params: { q: query }
        }
    );

    if (!Array.isArray(response.data)) {
        throw new Error('Некорректный ответ поиска авторов');
    }

    return response.data;
}

export function useGenerateSummary(): (
    graph: SerializableGraph
) => Promise<string> {
    return useCallback(async (graph) => {
        const response = await api.post<SummaryResponse>(
            '/ai/summary',
            graph
        );
        if (typeof response.data?.summary !== 'string' || !response.data.summary.trim()) {
            throw new Error('Backend returned an empty summary.');
        }
        return response.data.summary;
    }, []);
}

// Search by the scientific topics already stored in PostgreSQL.
export type TopicInfo = {
    topic_id: string;
    topic_name: string;
    article_count: number;
};

export type TopicClusterAuthor = {
    author_id: number;
    openalex_id: string;
    name: string;
};

export type TopicCluster = {
    community_id: number;
    member_count: number;
    topic_weight: number;
    topic_article_count: number;
    authors: TopicClusterAuthor[];
};

export async function fetchTopics(): Promise<TopicInfo[]> {
    const response = await api.get<TopicInfo[]>('/topics');
    if (!Array.isArray(response.data)) {
        throw new Error('Сервер вернул некорректный список тем');
    }
    return response.data;
}

export async function fetchClustersByTopic(
    algorithm: AlgorithmMode,
    topicId: string,
    filters: { minMembers: number; minTopicWeight: number; sort: 'id' | 'size' | 'weight' }
): Promise<TopicCluster[]> {
    const response = await api.get<TopicCluster[]>(
        `/clusters/${algorithm}/topics`,
        { params: {
            topic_id: topicId,
            min_members: filters.minMembers,
            min_topic_weight: filters.minTopicWeight,
            sort: filters.sort,
        } }
    );
    if (!Array.isArray(response.data)) {
        throw new Error('Сервер вернул некорректный список кластеров');
    }
    return response.data;
}

// Search authors by their own publications with the selected topic.
export type TopicAuthor = {
    author_id: number;
    openalex_id: string;
    name: string;
    institution_name: string | null;
    article_count: number;
    last_year: number | null;
};

export type TopicAuthorsPage = {
    items: TopicAuthor[];
    has_more: boolean;
    limit: number;
    offset: number;
};

export async function fetchAuthorsByTopic(
    topicId: string,
    filters: {
        organization: string;
        name: string;
        minArticles: number;
        yearFrom: number;
        yearTo: number;
        minScore: number;
        minCollaborators: number;
        sort: 'articles' | 'recent' | 'name';
        limit: number;
        offset: number;
    }
): Promise<TopicAuthorsPage> {
    const response = await api.get<TopicAuthorsPage>(
        '/authors/by-topic',
        { params: {
            // FIX: пустая строка означает «все темы».
            topic_id: topicId ?? '',
            organization: filters.organization,
            name: filters.name,
            min_articles: filters.minArticles,
            year_from: filters.yearFrom,
            year_to: filters.yearTo,
            min_score: filters.minScore,
            min_collaborators: filters.minCollaborators,
            sort: filters.sort,
            limit: filters.limit,
            offset: filters.offset,
        } }
    );
    if (!Array.isArray(response.data?.items) ||
        typeof response.data?.has_more !== 'boolean') {
        throw new Error('Сервер вернул некорректный список авторов по теме');
    }
    return response.data;
}

export async function fetchClusterNeighborhood(
  algorithm: AlgorithmMode,
  communityId: number,
  depth: number,
  cap: number
): Promise<GraphResponse> {
  const response = await api.get<ApiGraphResponse>(
    '/graph/cluster-neighborhood',
    {
      params: {
        algorithm,
        community_id: communityId,
        depth,
        v_cap: cap,
      },
    }
  );
  const data = response.data;
  if (!data || !Array.isArray(data.nodes) || !Array.isArray(data.links)) {
    throw new Error('Некорректный ответ сервера');
  }
  const memberships = new Map<string, number[]>();
  const nodes: GraphNode[] = data.nodes.map((node) => {
    const id = String(node.id);
    const communityIds = (node.communities ?? [])
      .map((community) => community.community_id)
      .filter(Number.isInteger);
    if (communityIds.length === 0 && node.community_id != null) {
      communityIds.push(node.community_id);
    }
    memberships.set(id, [...new Set(communityIds)]);
    return {
      id,
      name: node.name,
      community_id: communityIds[0] ?? null,
      type: 'person',
      location: node.institution_name ? 'RU' : 'INT',
      info: node.institution_name ?? undefined,
      weighted_degree: node.weighted_degree,
      val: 1,
    };
  });
  const links: GraphLink[] = data.links.map((link) => ({
    source: String(link.source),
    target: String(link.target),
    weight: link.weight,
    isHidden: false,
  }));
  return { nodes, links, memberships };
}