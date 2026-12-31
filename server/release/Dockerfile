# From the unpacked package: docker compose -f docker/compose.yaml up -d --build
FROM scratch
COPY polygame_server polygame_net_cli /
COPY quests.txt /usr/local/share/polygame/quests.txt
COPY --chown=7777:7777 docker/data /data
USER 7777:7777
VOLUME /data
EXPOSE 7777/tcp
ENTRYPOINT ["/polygame_server", "--data", "/data"]
