FROM node:22-alpine
WORKDIR /lab
COPY package*.json ./
RUN npm ci --ignore-scripts --no-audit --no-fund
COPY run.mjs ./
CMD ["node", "run.mjs"]
