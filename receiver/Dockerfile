FROM node:22-bookworm-slim
WORKDIR /app
COPY package*.json ./
RUN npm ci
COPY tsconfig.json ./
COPY src ./src
COPY public ./public
RUN chown -R node:node /app
USER node
EXPOSE 8443
CMD ["npm", "start"]
