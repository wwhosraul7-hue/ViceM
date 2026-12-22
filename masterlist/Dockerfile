FROM node:22-alpine
WORKDIR /app
COPY package.json server.js ./
ENV PORT=8787
ENV TTL_SECONDS=120
EXPOSE 8787
CMD ["node", "server.js"]
